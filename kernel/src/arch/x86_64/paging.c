#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>

#include "../../memory/guard.h"
#include "../../memory/space_internal.h"
#include "cpuid.h"
#include "smp.h"
#if defined(SCENEOS_SPACE_SELF_TEST) || defined(SCENEOS_PROGRAM_SELF_TEST)
#include "../../tests/address_space.h"
#endif

#include <stddef.h>
#include <stdint.h>

#define X86_PAGE_PRESENT (UINT64_C(1) << 0)
#define X86_PAGE_WRITABLE (UINT64_C(1) << 1)
#define X86_PAGE_USER (UINT64_C(1) << 2)
/* 4 KiB leaf PWT + PCD selects PAT[3] (UC in the Limine entry contract). */
#define X86_PAGE_UC (UINT64_C(3) << 3)
#define X86_PAGE_HUGE (UINT64_C(1) << 7)
/* Software bit on non-leaf links only. Imported branches may have aliases. */
#define X86_TABLE_DYNAMIC (UINT64_C(1) << 9)
#define X86_PAGE_NO_EXECUTE (UINT64_C(1) << 63)
#define X86_PAGE_ADDRESS_MASK UINT64_C(0x000ffffffffff000)
#define X86_PAGE_ENTRY_COUNT 512U
#define SCENE_MAX_CLONED_TABLES 1024U

struct clone_record {
    uint64_t source;
    uint64_t destination;
    uint8_t level;
};

static uint64_t direct_map_offset;
static uint64_t physical_limit;
static uint64_t root_physical_address;
static uint64_t root_control_flags;
static bool paging_ready;
static bool paging_owned;
static struct clone_record clone_records[SCENE_MAX_CLONED_TABLES];
static size_t clone_record_count;
static size_t owned_tables;

struct scene_space {
    scene_space_id id;
    uint64_t root;
    size_t pins;
    struct scene_space *next;
};

static struct scene_space *spaces;
static struct scene_space *active[SCENE_BOOT_MAX_CPUS];
static scene_space_id next_space_id = 1;

#if defined(SCENEOS_SPACE_SELF_TEST) || defined(SCENEOS_PROGRAM_SELF_TEST)
/* Test-only deterministic physical allocation failure, local to new mappings. */
static size_t allocation_limit = SIZE_MAX;

void scene_test_space_allocation_limit(size_t count) {
    allocation_limit = count;
}
#endif

static uint64_t active_root(void) {
    const uint64_t flags = scene_arch_interrupts_save();
    const struct scene_space *space = active[scene_cpu_current()];
    const uint64_t root = space ? space->root : root_physical_address;
    scene_arch_interrupts_restore(flags);
    return root;
}

static bool is_canonical(uint64_t address) {
    const uint64_t upper = address >> 48U;
    const bool sign = ((address >> 47U) & 1U) != 0;
    return sign ? upper == UINT64_C(0xffff) : upper == 0;
}

static volatile uint64_t *physical_table(uint64_t physical_address) {
    if (physical_address > UINT64_MAX - direct_map_offset) {
        return 0;
    }
    return (volatile uint64_t *)(uintptr_t)(
        physical_address + direct_map_offset
    );
}

static void zero_table(volatile uint64_t *table) {
    for (size_t index = 0; index < X86_PAGE_ENTRY_COUNT; ++index) {
        table[index] = 0;
    }
}

static void release_frame(uint64_t physical) {
    if (!scene_physical_free(physical)) {
        scene_panic("Page table ownership mismatch");
    }
}

static bool allocate_zeroed(uint64_t *physical) {
#if defined(SCENEOS_SPACE_SELF_TEST) || defined(SCENEOS_PROGRAM_SELF_TEST)
    if (allocation_limit == 0) {
        return false;
    }
    if (allocation_limit != SIZE_MAX) {
        --allocation_limit;
    }
#endif
    if (!scene_physical_allocate(physical)) {
        return false;
    }
    volatile uint64_t *page = physical_table(*physical);
    if (page == 0) {
        release_frame(*physical);
        return false;
    }
    zero_table(page);
    return true;
}

static size_t index_at(uint64_t address, size_t level) {
    return (size_t)((address >> (12U + 9U * level)) & UINT64_C(0x1ff));
}

bool scene_paging_init(uint64_t hhdm_offset) {
    uint64_t control_register;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(control_register));

    const unsigned bits = x86_physical_bits();
    if (bits < 32U || bits > 52U) {
        return false;
    }
    physical_limit = UINT64_C(1) << bits;
    direct_map_offset = hhdm_offset;
    root_physical_address = control_register & X86_PAGE_ADDRESS_MASK;
    root_control_flags = control_register & UINT64_C(0xfff);
    paging_owned = false;
    paging_ready =
        hhdm_offset != 0 &&
        is_canonical(hhdm_offset) &&
        physical_table(root_physical_address) != 0;
    return paging_ready;
}

static bool find_clone(
    uint64_t source,
    uint8_t level,
    uint64_t *destination
) {
    for (size_t index = 0; index < clone_record_count; ++index) {
        if (clone_records[index].source == source &&
            clone_records[index].level == level) {
            *destination = clone_records[index].destination;
            return true;
        }
    }
    return false;
}

static bool clone_table(
    uint64_t source_physical,
    uint8_t level,
    uint64_t *destination_physical
) {
    if (find_clone(source_physical, level, destination_physical)) {
        return true;
    }
    if (clone_record_count >= SCENE_MAX_CLONED_TABLES) {
        return false;
    }

    uint64_t created_physical;
    if (!scene_physical_allocate(&created_physical)) {
        return false;
    }
    volatile uint64_t *source = physical_table(source_physical);
    volatile uint64_t *created = physical_table(created_physical);
    if (source == 0 || created == 0) {
        release_frame(created_physical);
        return false;
    }
    zero_table(created);

    clone_records[clone_record_count] = (struct clone_record){
        .source = source_physical,
        .destination = created_physical,
        .level = level
    };
    ++clone_record_count;

    for (size_t index = 0; index < X86_PAGE_ENTRY_COUNT; ++index) {
        const uint64_t entry = source[index];
        if ((entry & X86_PAGE_PRESENT) == 0) {
            continue;
        }
        if (level == 1U ||
            (level <= 3U && (entry & X86_PAGE_HUGE) != 0)) {
            created[index] = entry;
            continue;
        }

        uint64_t child_destination;
        if (!clone_table(
            entry & X86_PAGE_ADDRESS_MASK,
            (uint8_t)(level - 1U),
            &child_destination
        )) {
            return false;
        }
        created[index] =
            child_destination | (entry & ~(X86_PAGE_ADDRESS_MASK | X86_TABLE_DYNAMIC));
    }

    *destination_physical = created_physical;
    return true;
}

bool scene_paging_take_ownership(void) {
    if (!paging_ready) {
        return false;
    }
    if (paging_owned) {
        return true;
    }

    clone_record_count = 0;
    uint64_t new_root;
    if (!clone_table(root_physical_address, 4U, &new_root)) {
        while (clone_record_count != 0) {
            release_frame(clone_records[--clone_record_count].destination);
        }
        return false;
    }

    const uint64_t new_control_register = new_root | root_control_flags;
    __asm__ volatile (
        "mov %0, %%cr3"
        :
        : "r"(new_control_register)
        : "memory"
    );
    root_physical_address = new_root;
    owned_tables = clone_record_count;
    paging_owned = true;
    return true;
}

/* All live roots share one kernel subtree. Only the PML4 link is copied.
 * Update every copy before invalidating translations or recycling the PDPT. */
static void mirror_kernel_link(uint64_t address, uint64_t entry) {
    const size_t index = index_at(address, 3);
    for (struct scene_space *space = spaces; space != 0; space = space->next) {
        physical_table(space->root)[index] = entry & ~X86_PAGE_USER;
    }
}

#if defined(SCENEOS_SPACE_SELF_TEST)
/* Check copies directly. A stale root pointing to a zeroed frame could
 * otherwise pass a check that only walks down to a missing leaf. */
bool scene_test_kernel_branch(uintptr_t address, bool present) {
    const size_t index = index_at(address, 3);
    const uint64_t mask = X86_PAGE_ADDRESS_MASK | X86_PAGE_PRESENT |
        X86_TABLE_DYNAMIC | X86_PAGE_USER | X86_PAGE_WRITABLE;
    const uint64_t entry = physical_table(root_physical_address)[index] & mask;
    const uint64_t expected = X86_PAGE_PRESENT | X86_TABLE_DYNAMIC | X86_PAGE_WRITABLE;
    if (present ? (entry & ~X86_PAGE_ADDRESS_MASK) != expected : entry != 0) {
        return false;
    }
    for (struct scene_space *space = spaces; space != 0; space = space->next) {
        if ((physical_table(space->root)[index] & mask) != entry) {
            return false;
        }
    }
    return true;
}
#endif

static bool map_page(
    uint64_t root,
    uint64_t virtual_address,
    uint64_t physical_address,
    uint64_t flags
) {
    const bool user = (flags & SCENE_PAGE_USER) != 0;
    const uint64_t wx = SCENE_PAGE_WRITABLE | SCENE_PAGE_EXECUTABLE;
    const bool device = (flags & SCENE_PAGE_DEVICE) != 0;
    if (!paging_owned || (flags & ~(wx | SCENE_PAGE_USER | SCENE_PAGE_DEVICE)) != 0 ||
        (device && (user || virtual_address < SCENE_USER_LIMIT || (flags & SCENE_PAGE_EXECUTABLE))) ||
        (user && (virtual_address >= SCENE_USER_LIMIT || (flags & wx) == wx)) ||
        !is_canonical(virtual_address) ||
        (virtual_address & (SCENE_PAGE_SIZE - 1U)) != 0 ||
        (physical_address & (SCENE_PAGE_SIZE - 1U)) != 0 ||
        physical_address >= physical_limit) {
        return false;
    }

    volatile uint64_t *table = physical_table(root);
    if (table == 0) {
        return false;
    }
    /* Build a missing suffix off-tree. Publish its first link only when all
     * allocations succeeded, so failure cannot leak a partial table path. */
    uint64_t created[3];
    size_t count = 0;
    volatile uint64_t *link = 0;
    const uint64_t branch = X86_PAGE_PRESENT | X86_PAGE_WRITABLE | X86_TABLE_DYNAMIC |
        (user ? X86_PAGE_USER : 0);
    for (size_t level = 3; level != 0; --level) {
        const size_t index = index_at(virtual_address, level);
        const uint64_t current = table[index];
        if ((current & X86_PAGE_PRESENT) != 0) {
            if ((current & X86_PAGE_HUGE) != 0 ||
                (user && (current & X86_PAGE_USER) == 0)) {
                return false;
            }
            table = physical_table(current & X86_PAGE_ADDRESS_MASK);
            if (table == 0) {
                return false;
            }
            continue;
        }
        if (!allocate_zeroed(&created[count])) {
            while (count != 0) {
                release_frame(created[--count]);
            }
            return false;
        }
        if (link == 0) {
            link = &table[index];
        } else {
            table[index] = created[count] | branch;
        }
        table = physical_table(created[count++]);
    }
    const size_t leaf = index_at(virtual_address, 0);
    if ((table[leaf] & X86_PAGE_PRESENT) != 0) {
        return false;
    }

    uint64_t entry = physical_address | X86_PAGE_PRESENT;
    if (device) {
        entry |= X86_PAGE_UC;
    }
    if ((flags & SCENE_PAGE_WRITABLE) != 0) {
        entry |= X86_PAGE_WRITABLE;
    }
    if (user) {
        entry |= X86_PAGE_USER;
    }
    if ((flags & SCENE_PAGE_EXECUTABLE) == 0) {
        entry |= X86_PAGE_NO_EXECUTE;
    }
    table[leaf] = entry;
    if (link != 0) {
        *link = created[0] | branch;
        owned_tables += count;
        if (count == 3U && virtual_address >= SCENE_USER_LIMIT) {
            mirror_kernel_link(virtual_address, *link);
        }
    }
    __asm__ volatile ("invlpg (%0)" : : "r"(virtual_address) : "memory");
    return true;
}

static bool map_new_page(
    uint64_t root, uint64_t virtual_address, uint64_t flags, const void *data, size_t size
) {
    uint64_t physical_address;
    if (!allocate_zeroed(&physical_address)) {
        return false;
    }
    volatile uint8_t *page = (volatile uint8_t *)physical_table(physical_address);
    const uint8_t *source = data;
    for (size_t i = 0; i < size; ++i) {
        page[i] = source[i];
    }
    if (!map_page(root, virtual_address, physical_address, flags)) {
        release_frame(physical_address);
        return false;
    }
    return true;
}

static bool empty_table(const volatile uint64_t *table) {
    for (size_t i = 0; i < X86_PAGE_ENTRY_COUNT; ++i) {
        if (table[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool unmap_page(
    uint64_t root,
    uint64_t virtual_address,
    uint64_t *physical_address
) {
    if (!paging_owned ||
        !is_canonical(virtual_address) ||
        (virtual_address & (SCENE_PAGE_SIZE - 1U)) != 0) {
        return false;
    }

    volatile uint64_t *parents[3];
    volatile uint64_t *table = physical_table(root);
    if (table == 0) {
        return false;
    }

    for (size_t level = 0; level < 3U; ++level) {
        parents[level] = &table[index_at(virtual_address, 3U - level)];
        const uint64_t entry = *parents[level];
        if ((entry & X86_PAGE_PRESENT) == 0 ||
            (entry & X86_PAGE_HUGE) != 0) {
            return false;
        }
        table = physical_table(entry & X86_PAGE_ADDRESS_MASK);
        if (table == 0) {
            return false;
        }
    }

    const size_t index = index_at(virtual_address, 0);
    const uint64_t leaf = table[index];
    if ((leaf & X86_PAGE_PRESENT) == 0) {
        return false;
    }
    table[index] = 0;
    uint64_t retired[3];
    size_t count = 0;
    for (size_t level = 3; level != 0; --level) {
        volatile uint64_t *link = parents[level - 1U];
        if ((*link & X86_TABLE_DYNAMIC) == 0 || !empty_table(table)) {
            break;
        }
        retired[count++] = *link & X86_PAGE_ADDRESS_MASK;
        *link = 0;
        if (level > 1U) {
            table = physical_table(*parents[level - 2U] & X86_PAGE_ADDRESS_MASK);
        } else if (virtual_address >= SCENE_USER_LIMIT) {
            mirror_kernel_link(virtual_address, 0);
        }
    }
    /* User roots migrate without retained PCIDs. Invalidate every online
     * CPU before reusing a removed frame or intermediate page table. */
    scene_smp_invalidate(virtual_address);
    owned_tables -= count;
    for (size_t i = 0; i < count; ++i) {
        release_frame(retired[i]);
    }
    if (physical_address != 0) {
        *physical_address = leaf & X86_PAGE_ADDRESS_MASK;
    }
    return true;
}

static bool translate_page(
    uint64_t root,
    uint64_t virtual_address,
    uint64_t *physical_address,
    uint64_t *flags
) {
    if (!paging_ready || !is_canonical(virtual_address) ||
        physical_address == 0) {
        return false;
    }

    volatile uint64_t *table = physical_table(root);
    if (table == 0) {
        return false;
    }

    uint64_t effective = SCENE_PAGE_WRITABLE | SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE;
    for (size_t level = 0; level < 4U; ++level) {
        const uint64_t entry = table[index_at(virtual_address, 3U - level)];
        if ((entry & X86_PAGE_PRESENT) == 0 ||
            (level != 3U && (entry & X86_PAGE_HUGE) != 0)) {
            return false;
        }
        if ((entry & X86_PAGE_WRITABLE) == 0) {
            effective &= ~(uint64_t)SCENE_PAGE_WRITABLE;
        }
        if ((entry & X86_PAGE_USER) == 0) {
            effective &= ~(uint64_t)SCENE_PAGE_USER;
        }
        if ((entry & X86_PAGE_NO_EXECUTE) != 0) {
            effective &= ~(uint64_t)SCENE_PAGE_EXECUTABLE;
        }
        if (level == 3U) {
            if ((entry & (X86_PAGE_UC | X86_PAGE_HUGE)) == X86_PAGE_UC) {
                effective |= SCENE_PAGE_DEVICE;
            }
            *physical_address = (entry & X86_PAGE_ADDRESS_MASK) |
                (virtual_address & (SCENE_PAGE_SIZE - 1U));
            if (flags != 0) {
                *flags = effective;
            }
            return true;
        }
        table = physical_table(entry & X86_PAGE_ADDRESS_MASK);
        if (table == 0) {
            return false;
        }
    }
    return false;
}

bool scene_paging_map(
    uint64_t virtual_address, uint64_t physical_address, uint64_t flags
) {
    const bool acquired = scene_memory_guard_enter();
    const bool mapped = (virtual_address >= SCENE_USER_LIMIT ||
        (scene_cpu_current() == 0 && active[0] == 0)) &&
        map_page(root_physical_address, virtual_address, physical_address, flags);
    scene_memory_guard_leave(acquired);
    return mapped;
}

bool scene_paging_map_new(uint64_t virtual_address, uint64_t flags) {
    if (flags & SCENE_PAGE_DEVICE) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    const bool mapped = (virtual_address >= SCENE_USER_LIMIT ||
        (scene_cpu_current() == 0 && active[0] == 0)) &&
        map_new_page(root_physical_address, virtual_address, flags, 0, 0);
    scene_memory_guard_leave(acquired);
    return mapped;
}

bool scene_paging_unmap(uint64_t virtual_address, uint64_t *physical_address) {
    const bool acquired = scene_memory_guard_enter();
    const bool removed = (virtual_address >= SCENE_USER_LIMIT ||
        (scene_cpu_current() == 0 && active[0] == 0)) &&
        unmap_page(root_physical_address, virtual_address, physical_address);
    scene_memory_guard_leave(acquired);
    return removed;
}

bool scene_paging_translate(uint64_t virtual_address, uint64_t *physical_address) {
    const bool acquired = scene_memory_guard_enter();
    const bool found = translate_page(active_root(), virtual_address, physical_address, 0);
    scene_memory_guard_leave(acquired);
    return found;
}

bool scene_paging_query_flags(uint64_t virtual_address, uint64_t *flags) {
    if (flags == 0) {
        return false;
    }
    uint64_t physical;
    const bool acquired = scene_memory_guard_enter();
    const bool found = translate_page(active_root(), virtual_address, &physical, flags);
    scene_memory_guard_leave(acquired);
    return found;
}

uint64_t scene_paging_root(void) {
    return active_root();
}

bool scene_paging_is_owned(void) {
    return paging_owned;
}

size_t scene_paging_owned_table_count(void) {
    const bool acquired = scene_memory_guard_enter();
    const size_t count = paging_owned ? owned_tables : 0;
    scene_memory_guard_leave(acquired);
    return count;
}

/* The memory lock protects the space list. The BSP owns pins through
 * final reap. Each CPU changes only its own active root with IF clear. */
static struct scene_space *find_space(scene_space_id id) {
    for (struct scene_space *space = spaces; space != 0; space = space->next) {
        if (space->id == id) {
            return space;
        }
    }
    return 0;
}

bool scene_space_create(scene_space_id *id) {
    if (!paging_owned || id == 0 || !scene_arch_interrupts_enabled() || scene_cpu_current() != 0) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    struct scene_space *space = next_space_id == 0 ? 0 :
        scene_heap_allocate(sizeof(*space), _Alignof(struct scene_space));
    if (space == 0 || !allocate_zeroed(&space->root)) {
        if (space != 0 && !scene_heap_free(space)) {
            scene_panic("Cannot roll back address space");
        }
        scene_memory_guard_leave(acquired);
        return false;
    }
    volatile uint64_t *root = physical_table(space->root);
    const volatile uint64_t *kernel = physical_table(root_physical_address);
    for (size_t i = X86_PAGE_ENTRY_COUNT / 2U; i < X86_PAGE_ENTRY_COUNT; ++i) {
        root[i] = kernel[i] & ~X86_PAGE_USER;
    }
    space->pins = 0;
    space->id = next_space_id++;
    space->next = spaces;
    spaces = space;
    ++owned_tables;
    *id = space->id;
    scene_memory_guard_leave(acquired);
    return true;
}

/* Private leaves are always freshly allocated, never borrowed or aliased.
 * Do not recurse into the shared high half. Depth is at most four. */
static void free_private_tables(uint64_t physical, size_t level) {
    const volatile uint64_t *table = physical_table(physical);
    const size_t end = level == 3U ? X86_PAGE_ENTRY_COUNT / 2U : X86_PAGE_ENTRY_COUNT;
    for (size_t i = 0; i < end; ++i) {
        const uint64_t entry = table[i];
        if ((entry & X86_PAGE_PRESENT) == 0) {
            continue;
        }
        if ((entry & X86_PAGE_USER) == 0 || (entry & X86_PAGE_HUGE) != 0) {
            scene_panic("Invalid private mapping");
        }
        if (level == 0) {
            release_frame(entry & X86_PAGE_ADDRESS_MASK);
        } else {
            free_private_tables(entry & X86_PAGE_ADDRESS_MASK, level - 1U);
        }
    }
    --owned_tables;
    release_frame(physical);
}

bool scene_space_destroy(scene_space_id id) {
    if (id == SCENE_KERNEL_SPACE || !scene_arch_interrupts_enabled() || scene_cpu_current() != 0) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    struct scene_space **link = &spaces;
    while (*link != 0 && (*link)->id != id) {
        link = &(*link)->next;
    }
    struct scene_space *space = *link;
    if (space == 0 || space == active[0] || space->pins != 0) {
        scene_memory_guard_leave(acquired);
        return false;
    }
    *link = space->next;
    free_private_tables(space->root, 3U);
    if (!scene_heap_free(space)) {
        scene_panic("Address space release failed");
    }
    scene_memory_guard_leave(acquired);
    return true;
}

bool scene_space_map(
    scene_space_id id, uintptr_t address, uint64_t flags, const void *data, size_t size
) {
    if (!scene_arch_interrupts_enabled() || scene_cpu_current() != 0 || address < SCENE_PAGE_SIZE ||
        address >= SCENE_USER_LIMIT || (flags & SCENE_PAGE_USER) == 0 ||
        size > SCENE_PAGE_SIZE || (size != 0 && (!is_canonical((uintptr_t)data) ||
            (uintptr_t)data < SCENE_USER_LIMIT || size - 1U > UINTPTR_MAX - (uintptr_t)data))) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    struct scene_space *space = find_space(id);
    const bool mapped = space != 0 && map_new_page(space->root, address, flags, data, size);
    scene_memory_guard_leave(acquired);
    return mapped;
}

bool scene_space_seal(scene_space_id id, uintptr_t address, bool executable) {
    if (!scene_arch_interrupts_enabled() || scene_cpu_current() != 0 || address < SCENE_PAGE_SIZE ||
        address >= SCENE_USER_LIMIT || (address & (SCENE_PAGE_SIZE - 1U))) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    struct scene_space *space = find_space(id);
    uint64_t physical, flags;
    bool changed = false;
    if (space && translate_page(space->root, address, &physical, &flags) &&
        flags == (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)) {
        volatile uint64_t *table = physical_table(space->root);
        for (size_t level = 3; level; --level) {
            table = physical_table(table[index_at(address, level)] & X86_PAGE_ADDRESS_MASK);
        }
        volatile uint64_t *entry = &table[index_at(address, 0)];
        /* One aligned store. Never expose a writable executable leaf. */
        *entry &= ~(X86_PAGE_WRITABLE | (executable ? X86_PAGE_NO_EXECUTE : 0));
        scene_smp_invalidate(address);
        changed = true;
    }
    scene_memory_guard_leave(acquired);
    return changed;
}

bool scene_space_unmap(scene_space_id id, uintptr_t address) {
    if (!scene_arch_interrupts_enabled() || scene_cpu_current() != 0 || address >= SCENE_USER_LIMIT) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    struct scene_space *space = find_space(id);
    uint64_t physical;
    const bool removed = space != 0 && unmap_page(space->root, address, &physical);
    if (removed) {
        release_frame(physical);
    }
    scene_memory_guard_leave(acquired);
    return removed;
}

bool scene_space_query(
    scene_space_id id, uintptr_t address, uint64_t *physical, uint64_t *flags
) {
    if (!scene_arch_interrupts_enabled() || scene_cpu_current() != 0 || address >= SCENE_USER_LIMIT ||
        physical == 0 || flags == 0 || physical == flags) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    const struct scene_space *space = find_space(id);
    const bool found = space != 0 && translate_page(space->root, address, physical, flags);
    scene_memory_guard_leave(acquired);
    return found;
}

static bool copy_range(
    scene_space_id id, uintptr_t address, uint8_t *out, const uint8_t *in, size_t size
) {
    const bool write = in != 0;
    const uintptr_t buffer = write ? (uintptr_t)in : (uintptr_t)out;
    /* A migrating syscall may copy out only to its own pinned private
     * space. Kernel AP jobs cannot write another process's memory. */
    if ((write && scene_cpu_current() != 0 &&
            (id == SCENE_KERNEL_SPACE || id != scene_space_current())) ||
        address < SCENE_PAGE_SIZE || address >= SCENE_USER_LIMIT ||
        size > SCENE_USER_LIMIT - address || !scene_arch_interrupts_enabled() ||
        (size != 0 && (!is_canonical(buffer) || buffer < SCENE_USER_LIMIT ||
            size - 1U > UINTPTR_MAX - buffer))) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    const struct scene_space *space = find_space(id);
    const uint64_t required = SCENE_PAGE_USER | (write ? SCENE_PAGE_WRITABLE : 0U);
    bool valid = space != 0;
    for (unsigned pass = 0; pass < 2U && valid; ++pass) {
        size_t offset = 0;
        while (offset < size) {
            uint64_t physical;
            uint64_t flags;
            if (!translate_page(space->root, address + offset, &physical, &flags) ||
                (flags & required) != required) {
                valid = false;
                break;
            }
            const size_t remaining = SCENE_PAGE_SIZE - (physical & (SCENE_PAGE_SIZE - 1U));
            const size_t count = remaining < size - offset ? remaining : size - offset;
            if (pass != 0) {
                volatile uint8_t *bytes = (volatile uint8_t *)physical_table(
                    physical & ~(SCENE_PAGE_SIZE - 1U)
                ) + (physical & (SCENE_PAGE_SIZE - 1U));
                for (size_t i = 0; i < count; ++i) {
                    if (write) {
                        bytes[i] = in[offset + i];
                    } else {
                        out[offset + i] = bytes[i];
                    }
                }
            }
            offset += count;
        }
    }
    scene_memory_guard_leave(acquired);
    return valid;
}

bool scene_space_read(scene_space_id id, uintptr_t address, void *buffer, size_t size) {
    return copy_range(id, address, buffer, 0, size);
}

bool scene_space_write(scene_space_id id, uintptr_t address, const void *buffer, size_t size) {
    return copy_range(id, address, 0, buffer, size);
}

scene_space_id scene_space_current(void) {
    const uint64_t flags = scene_arch_interrupts_save();
    const struct scene_space *space = active[scene_cpu_current()];
    const scene_space_id id = space ? space->id : SCENE_KERNEL_SPACE;
    scene_arch_interrupts_restore(flags);
    return id;
}

struct scene_space *scene_space_pin(scene_space_id id) {
    struct scene_space *space = find_space(id);
    if (space == 0 || space->pins == SIZE_MAX) {
        return 0;
    }
    ++space->pins;
    return space;
}

void scene_space_unpin(struct scene_space *space) {
    if (space != 0) {
        if (space->pins == 0) {
            scene_panic("Address space reference underflow");
        }
        --space->pins;
    }
}

void scene_space_switch(struct scene_space *space) {
    const size_t cpu = scene_cpu_current();
    if (active[cpu] == space) {
        return;
    }
    const uint64_t root = space != 0 ? space->root : root_physical_address;
    __asm__ volatile ("mov %0, %%cr3" : : "r"(root | root_control_flags) : "memory");
    active[cpu] = space;
}
