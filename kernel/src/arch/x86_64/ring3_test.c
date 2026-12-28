#include "ring3_test.h"
#include "../../tests/ring3.h"

#include <scene/arch.h>
#include <scene/descriptors.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>

/* One unused lower-half subtree. No external images, pointers or entry
 * points are accepted. All code in this file is confined to --ring3. */
#define USER_CODE UINT64_C(0x0000200000000000)
#define STAGING UINT64_C(0xffffb00000002000)
#define SUPERVISOR_PAGE (USER_CODE + 6U * SCENE_PAGE_SIZE)
#define SUPERVISOR_TREE UINT64_C(0x0000300000000000)
#define USER_RX (SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE)
#define USER_RW (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)
#define USER_CS 0x33U
#define USER_SS 0x2bU
#define REPLY UINT64_C(0x53434e45)
#define CANARY UINT64_C(0x12345678)

extern const uint8_t scene_ring3_begin[], scene_ring3_reply[], scene_ring3_poll[];
extern const uint8_t scene_ring3_done[], scene_ring3_end[];
extern const uint8_t scene_ring3_write[], scene_ring3_read[], scene_ring3_guard[];
extern const uint8_t scene_ring3_jump[], scene_ring3_resume[];
extern _Noreturn void scene_ring3_enter(uintptr_t code, uintptr_t top, scene_thread_id id);
extern _Noreturn void scene_ring3_finish(void);

struct probe {
    scene_thread_id id;
    uintptr_t kernel_top;
    uintptr_t user_top;
    unsigned faults;
    bool replied;
    bool tick;
    bool finished;
};

static struct probe probes[2];
static struct probe *active;

static uintptr_t user_address(const uint8_t *label) {
    return USER_CODE + ((uintptr_t)label - (uintptr_t)scene_ring3_begin);
}

static bool has_flags(uintptr_t address, uint64_t expected) {
    uint64_t flags;
    return scene_paging_query_flags(address, &flags) && flags == expected;
}

static bool unmapped(uintptr_t address) {
    uint64_t untouched = UINT64_MAX;
    return !scene_paging_query_flags(address, &untouched) && untouched == UINT64_MAX;
}

static bool release_page(uintptr_t address) {
    uint64_t physical;
    return scene_paging_unmap(address, &physical) && scene_physical_free(physical) &&
        unmapped(address);
}

static bool map_code(void) {
    const size_t size = (uintptr_t)scene_ring3_end - (uintptr_t)scene_ring3_begin;
    if (size == 0 || size > SCENE_PAGE_SIZE ||
        !scene_paging_map_new(STAGING, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    volatile uint8_t *dest = (volatile uint8_t *)(uintptr_t)STAGING;
    for (size_t i = 0; i < size; ++i) {
        dest[i] = scene_ring3_begin[i];
    }
    uint64_t physical;
    if (!scene_paging_unmap(STAGING, &physical)) {
        return false;
    }
    if (!scene_paging_map(USER_CODE, physical, USER_RX)) {
        (void)scene_physical_free(physical);
        return false;
    }
    return unmapped(STAGING) && has_flags(USER_CODE, USER_RX);
}

static void enter_user(void *context) {
    struct probe *probe = context;
    if (active != 0 || scene_thread_current() != probe->id ||
        scene_arch_kernel_stack_top() != probe->kernel_top) {
        scene_panic("Wrong Ring 3 worker");
    }
    active = probe;
    scene_ring3_enter(USER_CODE, probe->user_top, probe->id);
}

static struct probe *check_frame(const struct scene_interrupt_frame *frame) {
    struct probe *probe = active;
    if (probe == 0 || scene_arch_interrupts_enabled() ||
        scene_thread_current() != probe->id ||
        scene_arch_kernel_stack_top() != probe->kernel_top ||
        (uintptr_t)frame + sizeof(*frame) != probe->kernel_top ||
        frame->code_segment != USER_CS || frame->stack_segment != USER_SS ||
        (frame->flags & UINT64_C(0x3200)) != UINT64_C(0x200) ||
        ((frame->instruction_pointer < USER_CODE ||
            frame->instruction_pointer >= user_address(scene_ring3_end)) &&
            !(probe->faults == 3U && frame->instruction_pointer == probe->user_top - 16U)) ||
        (frame->stack_pointer != probe->user_top &&
            frame->stack_pointer != probe->user_top - sizeof(uint64_t)) ||
        frame->rdi != probe->id || (probe->replied && frame->r8 != CANARY) ||
        (frame->vector != 14U && frame->error_code != 0)) {
        scene_panic("Invalid Ring 3 interrupt frame");
    }
    return probe;
}

void scene_ring3_test_tick(const struct scene_interrupt_frame *frame) {
    struct probe *probe = check_frame(frame);
    if (probe->replied) {
        /* A PIT interrupt from user mode is the only way out of the loop. */
        probe->tick = true;
    }
}

static void expected_fault(struct probe *probe, struct scene_interrupt_frame *frame) {
    uintptr_t address;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(address));
    const uintptr_t sp = probe->user_top - sizeof(uint64_t);
    const struct {
        uintptr_t ip;
        uintptr_t address;
        uint64_t error;
        const uint8_t *resume;
    } cases[] = {
        {user_address(scene_ring3_write), USER_CODE, 7U, scene_ring3_read},
        {user_address(scene_ring3_read), SUPERVISOR_PAGE, 5U, scene_ring3_guard},
        {user_address(scene_ring3_guard), sp - SCENE_PAGE_SIZE, 4U, scene_ring3_jump},
        {sp - 8U, sp - 8U, 21U, scene_ring3_resume}
    };
    const size_t i = probe->faults;
    if (!probe->tick || frame->stack_pointer != sp || i >= sizeof(cases) / sizeof(cases[0]) ||
        frame->instruction_pointer != cases[i].ip || address != cases[i].address ||
        frame->error_code != cases[i].error) {
        scene_log_hex("Unexpected user fault RIP: ", frame->instruction_pointer);
        scene_log_hex("Unexpected user fault CR2: ", address);
        scene_log_hex("Unexpected user fault error: ", frame->error_code);
        scene_panic("Unexpected Ring 3 page fault");
    }
    ++probe->faults;
    frame->instruction_pointer = user_address(cases[i].resume);
}

void scene_ring3_test_dispatch(struct scene_interrupt_frame *frame) {
    struct probe *probe = check_frame(frame);
    if (frame->vector == 14U) {
        expected_fault(probe, frame);
        return;
    }
    if (!probe->replied && frame->rax == 1U && frame->r8 == CANARY &&
        frame->instruction_pointer == user_address(scene_ring3_reply) &&
        frame->stack_pointer == probe->user_top - sizeof(uint64_t)) {
        probe->replied = true;
        frame->rax = REPLY;
        return;
    }
    if (probe->replied && frame->rax == 3U && probe->faults == 0 &&
        frame->instruction_pointer == user_address(scene_ring3_poll) &&
        frame->stack_pointer == probe->user_top - sizeof(uint64_t)) {
        frame->rax = probe->tick ? 1U : 0U;
        return;
    }
    if (!probe->replied || !probe->tick || probe->faults != 4U || frame->rax != 2U ||
        frame->rsi != probe->id || frame->stack_pointer != probe->user_top ||
        frame->instruction_pointer != user_address(scene_ring3_done)) {
        scene_panic("Unexpected Ring 3 test request");
    }
    /* The kernel chooses every part of the return target. Never reuse the
     * abandoned C call chain or a user-provided kernel stack pointer. */
    frame->instruction_pointer = (uintptr_t)scene_ring3_finish;
    frame->code_segment = 0x08;
    frame->flags = 2;
    frame->stack_pointer = probe->kernel_top;
    frame->stack_segment = 0x10;
    probe->finished = true;
    active = 0;
}

static bool run_pair(void) {
    if (!map_code() || !scene_paging_map_new(SUPERVISOR_PAGE, SCENE_PAGE_WRITABLE) ||
        !has_flags(SUPERVISOR_PAGE, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    for (size_t i = 0; i < 2U; ++i) {
        struct probe *probe = &probes[i];
        const uintptr_t stack = USER_CODE + (2U + 2U * i) * SCENE_PAGE_SIZE;
        probe->user_top = stack + SCENE_PAGE_SIZE;
        probe->faults = 0;
        probe->replied = false;
        probe->tick = false;
        probe->finished = false;
        struct scene_thread_info info;
        if (!unmapped(stack - SCENE_PAGE_SIZE) || !unmapped(probe->user_top) ||
            !scene_paging_map_new(stack, USER_RW) || !has_flags(stack, USER_RW) ||
            !scene_thread_create(enter_user, probe, &probe->id) ||
            !scene_thread_get_info(probe->id, &info) ||
            !has_flags(info.stack_top - 1U, SCENE_PAGE_WRITABLE)) {
            return false;
        }
        probe->kernel_top = info.stack_top;
    }
    const uintptr_t bootstrap_top = scene_arch_kernel_stack_top();
    if (probes[0].kernel_top == probes[1].kernel_top || !scene_thread_yield() ||
        scene_arch_kernel_stack_top() != bootstrap_top || active != 0) {
        return false;
    }
    for (size_t i = 0; i < 2U; ++i) {
        const struct probe *probe = &probes[i];
        if (!probe->finished || !scene_thread_reap(probe->id) ||
            !unmapped(probe->kernel_top - 1U) ||
            !release_page(probe->user_top - SCENE_PAGE_SIZE)) {
            return false;
        }
    }
    return release_page(SUPERVISOR_PAGE) && release_page(USER_CODE) &&
        scene_thread_count() == 1U;
}

bool scene_ring3_self_test(void) {
    const uint64_t before = scene_physical_free_pages();
    if (!scene_arch_interrupts_enabled() || scene_thread_count() != 1U ||
        scene_paging_map_new(STAGING, USER_RW) ||
        scene_paging_map_new(USER_CODE, USER_RW | SCENE_PAGE_EXECUTABLE) ||
        scene_paging_map_new(USER_CODE, UINT64_C(8)) ||
        scene_physical_free_pages() != before || !unmapped(USER_CODE)) {
        return false;
    }
    if (!scene_paging_map_new(SUPERVISOR_TREE, SCENE_PAGE_WRITABLE) ||
        scene_paging_map_new(SUPERVISOR_TREE + SCENE_PAGE_SIZE, USER_RW) ||
        !unmapped(SUPERVISOR_TREE + SCENE_PAGE_SIZE) ||
        !has_flags(SUPERVISOR_TREE, SCENE_PAGE_WRITABLE) || !release_page(SUPERVISOR_TREE)) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    scene_ring3_test_gate(true);
    scene_arch_interrupts_restore(state);
    const bool first = run_pair();
    /* The first use retains intermediate tables. All later data and stack
     * allocations must balance exactly, including reused worker slots. */
    const uint64_t warmed = scene_physical_free_pages();
    const bool passed = first && run_pair() && scene_physical_free_pages() == warmed;
    const uint64_t previous = scene_arch_interrupts_save();
    scene_ring3_test_gate(false);
    scene_arch_interrupts_restore(previous);
    if (!passed || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("User mapping permissions and guards: verified");
    scene_log_line("Ring 3 interrupt frames on distinct worker stacks: verified");
    scene_log_line("Ring 3 PIT delivery and user return: verified");
    scene_log_line("Ring 3 code write, supervisor read, guard and NX faults: verified");
    scene_log_line("Ring 3 leaf and worker reclamation: verified");
    return true;
}
