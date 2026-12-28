#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>

#include "guard.h"

#define BLOCK_MAGIC UINT64_C(0x53434e424c4f434b)
#define MINIMUM_SPLIT 32U
#define HEAP_LIMIT (SCENE_HEAP_BASE + SCENE_HEAP_CAPACITY)
#define INITIAL_END (SCENE_HEAP_BASE + SCENE_HEAP_INITIAL_PAGES * SCENE_PAGE_SIZE)

struct heap_block {
    uint64_t magic;
    size_t size;
    struct heap_block *previous;
    struct heap_block *next;
    uintptr_t user;
};

static struct heap_block *first_block;
static struct heap_block *last_block;
static uint64_t committed_end = SCENE_HEAP_BASE;
static size_t allocated_bytes;
static bool heap_ready;

static uintptr_t block_end(const struct heap_block *block) {
    return (uintptr_t)(block + 1) + block->size;
}

/* Every page in [start, end) is exclusively owned by this heap. */
static void release_pages(uint64_t start, uint64_t end) {
    while (end > start) {
        end -= SCENE_PAGE_SIZE;
        uint64_t frame;
        if (!scene_paging_unmap(end, &frame) || !scene_physical_free(frame)) {
            scene_panic("Kernel heap page ownership lost");
        }
    }
}

/* Publish the new end only after the entire request is backed. Never
 * remove a conflicting mapping that caused map_new to fail. */
static bool grow_to(uint64_t end) {
    for (uint64_t cursor = committed_end; cursor < end; cursor += SCENE_PAGE_SIZE) {
        if (!scene_paging_map_new(cursor, SCENE_PAGE_WRITABLE)) {
            release_pages(committed_end, cursor);
            return false;
        }
    }
    committed_end = end;
    return true;
}

static uint64_t page_end(uint64_t address) {
    return (address + SCENE_PAGE_SIZE - 1U) & ~(SCENE_PAGE_SIZE - 1U);
}

/* The free suffix has no header. Its start is implicit in the final live
 * block, even if only a few bytes remain between that block and a boundary. */
static uintptr_t tail_start(void) {
    return last_block != 0 ? block_end(last_block) : SCENE_HEAP_BASE;
}

static void trim_tail(void) {
    struct heap_block *removed = last_block;
    last_block = removed->previous;
    if (last_block != 0) {
        last_block->next = 0;
    } else {
        first_block = 0;
    }
    const uint64_t needed = page_end(tail_start());
    const uint64_t end = needed < INITIAL_END ? INITIAL_END : needed;
    release_pages(end, committed_end);
    committed_end = end;
}

static bool layout(uintptr_t start, size_t size, size_t alignment,
        uintptr_t *user, size_t *consumed) {
    const size_t mask = alignment - 1U;
    if (HEAP_LIMIT - start < sizeof(struct heap_block)) {
        return false;
    }
    const uintptr_t payload = start + sizeof(struct heap_block);
    const size_t padding = (0U - payload) & mask;
    if (padding > HEAP_LIMIT - payload || size > HEAP_LIMIT - payload - padding) {
        return false;
    }
    const size_t rounding = _Alignof(struct heap_block) - 1U;
    *user = payload + padding;
    *consumed = (padding + size + rounding) & ~rounding;
    return true;
}

static void split_block(struct heap_block *block, size_t consumed) {
    const size_t remainder = block->size - consumed;
    if (remainder < sizeof(struct heap_block) + MINIMUM_SPLIT) {
        return;
    }
    /* Only interior holes have headers, so the successor always exists. */
    struct heap_block *tail = (struct heap_block *)((uintptr_t)(block + 1) + consumed);
    *tail = (struct heap_block){
        .magic = BLOCK_MAGIC,
        .size = remainder - sizeof(struct heap_block),
        .previous = block,
        .next = block->next,
        .user = 0
    };
    tail->next->previous = tail;
    block->next = tail;
    block->size = consumed;
}

static void merge_next(struct heap_block *block) {
    struct heap_block *next = block->next;
    block->size += sizeof(struct heap_block) + next->size;
    block->next = next->next;
    if (block->next != 0) {
        block->next->previous = block;
    } else {
        last_block = block;
    }
    next->magic = 0;
}

bool scene_heap_init(void) {
    if (heap_ready) {
        return false;
    }
    heap_ready = grow_to(INITIAL_END);
    return heap_ready;
}

static void *allocate_block(size_t size, size_t alignment) {
    if (!heap_ready || size == 0 || alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        return 0;
    }
    uintptr_t user;
    size_t consumed;
    for (struct heap_block *block = first_block; block != 0; block = block->next) {
        if (block->user != 0 || block->size < size ||
            !layout((uintptr_t)block, size, alignment, &user, &consumed) ||
            consumed > block->size) {
            continue;
        }
        split_block(block, consumed);
        block->user = user;
        allocated_bytes += block->size;
        return (void *)user;
    }

    const uintptr_t start = tail_start();
    if (!layout(start, size, alignment, &user, &consumed)) {
        return 0;
    }
    const uintptr_t end = start + sizeof(struct heap_block) + consumed;
    if (end > committed_end && !grow_to(page_end(end))) {
        return 0;
    }
    struct heap_block *created = (struct heap_block *)start;
    *created = (struct heap_block){
        .magic = BLOCK_MAGIC,
        .size = consumed,
        .previous = last_block,
        .next = 0,
        .user = user
    };
    if (last_block != 0) {
        last_block->next = created;
    } else {
        first_block = created;
    }
    last_block = created;
    allocated_bytes += consumed;
    return (void *)user;
}

static bool free_block(void *address) {
    const uintptr_t user = (uintptr_t)address;
    if (!heap_ready || user < SCENE_HEAP_BASE || user >= committed_end) {
        return false;
    }
    /* Do not treat caller-controlled payload or alignment padding as a
     * prefix from which to load and dereference a block pointer. */
    struct heap_block *block = first_block;
    while (block != 0 && block->user != user) {
        block = block->next;
    }
    if (block == 0 || block->magic != BLOCK_MAGIC) {
        return false;
    }

    allocated_bytes -= block->size;
    block->user = 0;
    if (block->next != 0 && block->next->user == 0) {
        merge_next(block);
    }
    if (block->previous != 0 && block->previous->user == 0) {
        block = block->previous;
        merge_next(block);
    }
    if (block == last_block) {
        trim_tail();
    }
    return true;
}

void *scene_heap_allocate(size_t size, size_t alignment) {
    const bool acquired = scene_memory_guard_enter();
    void *address = allocate_block(size, alignment);
    scene_memory_guard_leave(acquired);
    return address;
}

bool scene_heap_free(void *address) {
    const bool acquired = scene_memory_guard_enter();
    const bool released = free_block(address);
    scene_memory_guard_leave(acquired);
    return released;
}

size_t scene_heap_committed_pages(void) {
    const bool acquired = scene_memory_guard_enter();
    const size_t pages = (size_t)((committed_end - SCENE_HEAP_BASE) / SCENE_PAGE_SIZE);
    scene_memory_guard_leave(acquired);
    return pages;
}

size_t scene_heap_allocated_bytes(void) {
    const bool acquired = scene_memory_guard_enter();
    const size_t value = allocated_bytes;
    scene_memory_guard_leave(acquired);
    return value;
}
