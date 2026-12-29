#include <scene/arch.h>
#include <scene/audio.h>
#include <scene/cpu.h>
#include <scene/interrupts.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/process.h>
#include <scene/slab.h>
#include <scene/thread.h>
#include <scene/vfs.h>

#include "process_internal.h"
#include "ipc_internal.h"
#include "thread_internal.h"
#include "../memory/regions.h"

struct process {
    struct process *next;
    scene_pid pid;
    scene_pid parent;
    scene_space_id space;
    scene_thread_id thread;
    struct scene_image_start image;
    uintptr_t stack;
    enum scene_process_profile profile;
    bool orphan;
    bool exited;
    struct scene_exit_status status;
    struct scene_mailbox inbox;
    struct scene_files files;
    struct scene_regions regions;
};

_Static_assert(sizeof(struct process) <= SCENE_PAGE_SIZE - 128U, "Process exceeds slab space");

/* Only the BSP publishes, reparents and unlinks processes. These changes
 * share the condition lock with AP lookups and mailbox predicates. A BSP
 * reader with scheduling excluded can also walk the list directly. */
static struct scene_slab_cache process_cache = SCENE_SLAB_CACHE(struct process);
static struct process *processes;
static struct scene_wait_queue exits;
static scene_pid next_pid = 1;
static size_t count;

static struct process *current(void) {
    const scene_thread_id id = scene_thread_current();
    for (struct process *p = processes; p != 0; p = p->next) {
        if (p->thread == id) {
            return p;
        }
    }
    return 0;
}

struct scene_files *scene_process_files(void) {
    /* Each process has one thread. Its own descriptor table cannot be
     * replaced or closed behind it during a blocking system call. */
    const uint64_t state = scene_condition_lock();
    struct process *p = current();
    scene_condition_unlock(state);
    return p == 0 ? 0 : &p->files;
}

int64_t scene_process_memory(uint64_t number, uintptr_t value) {
    if (scene_cpu_current()) {
        return -SCENE_EINVAL;
    }
    /* This worker owns its space through exit. Large allocations can be
     * preempted between pages without exposing partial results to a peer. */
    const uint64_t state = scene_arch_interrupts_save();
    struct process *p = current();
    scene_arch_interrupts_restore(state);
    if (p == 0) {
        return -SCENE_EINVAL;
    }
    return number == SCENE_SYS_MAP_ANON ?
        scene_region_map(p->space, &p->regions, value) :
        scene_region_unmap(p->space, &p->regions, value);
}

int64_t scene_process_link(uint64_t mode, uintptr_t address, size_t length) {
    if (scene_cpu_current()) {
        return -SCENE_EINVAL;
    }
    const uint64_t state = scene_condition_lock();
    struct process *p = current();
    if (!p || p->profile != SCENE_PROCESS_LINKER) {
        scene_condition_unlock(state);
        return -SCENE_EACCES;
    }
    if (mode == SCENE_LINK_FINISH && !address && !length) {
        p->profile = SCENE_PROCESS_NATIVE;
        scene_condition_unlock(state);
        return 0;
    }
    scene_condition_unlock(state);
    return scene_region_seal(p->space, &p->regions, address, length, mode);
}

scene_pid scene_process_current(void) {
    const uint64_t state = scene_condition_lock();
    const struct process *p = current();
    const scene_pid pid = p == 0 ? SCENE_KERNEL_PID : p->pid;
    scene_condition_unlock(state);
    return pid;
}

bool scene_process_authorized(uint64_t number, uint64_t operation) {
    const uint64_t state = scene_condition_lock();
    const struct process *p = current();
    if (!p || !p->pid) {
        scene_panic("System call outside a user process");
    }
    const enum scene_process_profile profile = p->profile;
    scene_condition_unlock(state);
    if (profile == SCENE_PROCESS_NATIVE || profile == SCENE_PROCESS_LINKER) {
        return true;
    }
    /* CPU and clock are also available via the read-only scalar fast path.
     * Responders cannot initiate IPC, acquire handles or start children. */
    return number == SCENE_SYS_EXIT || number == SCENE_SYS_GETPID ||
        number == SCENE_SYS_GETPPID || number == SCENE_SYS_CPU || number == SCENE_SYS_CLOCK_NS ||
        (number == SCENE_SYS_REQUEST && (operation == SCENE_REQUEST_NEXT ||
            operation == SCENE_REQUEST_REPLY || operation == SCENE_REQUEST_PEER));
}

scene_pid scene_process_parent(void) {
    const uint64_t state = scene_condition_lock();
    const struct process *p = current();
    const scene_pid parent = p == 0 ? SCENE_KERNEL_PID : p->parent;
    scene_condition_unlock(state);
    return parent;
}

size_t scene_process_count(void) {
    const uint64_t state = scene_condition_lock();
    const size_t total = count;
    scene_condition_unlock(state);
    return total;
}

struct scene_mailbox *scene_process_mailbox(scene_pid pid, scene_pid *parent) {
    for (struct process *p = processes; p != 0; p = p->next) {
        if (p->pid == pid && !p->exited) {
            *parent = p->parent;
            return &p->inbox;
        }
    }
    return 0;
}

static void start(void *context) {
    const struct process *p = context;
    if (scene_space_current() != p->space || scene_process_current() != p->pid) {
        scene_panic("Wrong user process context");
    }
    /* Honor an inherited AP-only mask even for the first user instruction. */
    scene_arch_interrupts_disable();
    scene_thread_user_return();
    scene_arch_enter_user(p->image.entry, p->stack, p->pid, p->image.thread_pointer);
}

static bool prepare_stack(const struct process *p) {
    uint64_t physical;
    uint64_t flags;
    const uintptr_t bottom = SCENE_USER_STACK_TOP - SCENE_USER_STACK_SIZE;
    const uintptr_t tp = p->image.thread_pointer;
    uintptr_t self;
    if (tp != 0 && ((tp & 15U) != 0 || tp >= bottom - SCENE_PAGE_SIZE ||
        !scene_space_query(p->space, tp, &physical, &flags) ||
        flags != (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE) ||
        !scene_space_read(p->space, tp, &self, sizeof(self)) || self != tp)) {
        return false;
    }
    if (!scene_space_query(p->space, p->image.entry, &physical, &flags) ||
        flags != (SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE) ||
        scene_space_query(p->space, bottom - SCENE_PAGE_SIZE, &physical, &flags) ||
        scene_space_query(p->space, SCENE_USER_STACK_TOP, &physical, &flags)) {
        return false;
    }
    for (uintptr_t page = bottom; page < SCENE_USER_STACK_TOP; page += SCENE_PAGE_SIZE) {
        if (!scene_space_map(p->space, page, SCENE_PAGE_USER | SCENE_PAGE_WRITABLE, 0, 0)) {
            return false;
        }
    }
    return true;
}

static bool arguments(struct process *p, size_t argc, const char *const *argv) {
    p->stack = SCENE_USER_STACK_TOP;
    if (argc == 0) {
        return true; /* Raw entry used by kernel probes. */
    }
    uintptr_t words[SCENE_ARG_MAX + 2U];
    words[0] = argc;
    for (size_t i = 0; i < argc; ++i) {
        size_t size = 0;
        if (argv[i] == 0) {
            return false;
        }
        while (size < SCENE_ARG_LENGTH && argv[i][size] != 0) {
            ++size;
        }
        if (size == SCENE_ARG_LENGTH) {
            return false;
        }
        p->stack -= size + 1U;
        words[i + 1U] = p->stack;
        if (!scene_space_write(p->space, p->stack, argv[i], size + 1U)) {
            return false;
        }
    }
    words[argc + 1U] = 0;
    const size_t bytes = (argc + 2U) * sizeof(uintptr_t);
    p->stack = (p->stack - bytes) & ~UINT64_C(15);
    return scene_space_write(p->space, p->stack, words, bytes);
}

static void release(struct process *p) {
    if (p->space != SCENE_KERNEL_SPACE && !scene_space_destroy(p->space)) {
        scene_panic("Process address space teardown failed");
    }
    if (!scene_slab_free(&process_cache, p)) {
        scene_panic("Process teardown failed");
    }
}

bool scene_process_spawn(scene_image_loader loader, const void *image, scene_pid *pid) {
    return scene_process_spawn_args(loader, image, 0, 0, pid);
}

bool scene_process_spawn_args(scene_image_loader loader, const void *image,
    size_t argc, const char *const *argv, scene_pid *pid) {
    return scene_process_spawn_streams(loader, image, argc, argv, 0, SCENE_PROCESS_NATIVE, pid);
}

bool scene_process_spawn_streams(scene_image_loader loader, const void *image,
    size_t argc, const char *const *argv, const struct scene_streams *streams,
    enum scene_process_profile profile, scene_pid *pid) {
    struct scene_preemption_info info;
    if (loader == 0 || pid == 0 || argc > SCENE_ARG_MAX || (argc != 0 && argv == 0) ||
        (profile != SCENE_PROCESS_NATIVE && profile != SCENE_PROCESS_LINKER &&
            (profile != SCENE_PROCESS_RESPONDER || streams)) ||
        !scene_thread_preemption_get_info(&info) ||
        info.quantum_ticks == 0 || !scene_thread_preempt_disable()) {
        return false;
    }
    bool created = false;
    struct process *p = scene_slab_allocate(&process_cache);
    if (p != 0) {
        p->space = SCENE_KERNEL_SPACE;
        p->image = (struct scene_image_start){0};
        p->profile = profile;
        scene_files_init(&p->files, profile == SCENE_PROCESS_RESPONDER ? 0 : scene_process_files());
        if ((streams == 0 || scene_files_redirect(&p->files, streams->input, streams->output)) &&
            next_pid <= INT64_MAX && scene_space_create(&p->space) &&
            loader(p->space, image, &p->image) && prepare_stack(p) &&
            arguments(p, argc, argv) &&
            scene_thread_create_process(p->space, start, p, &p->thread)) {
            p->pid = next_pid++;
            p->parent = scene_process_current();
            p->orphan = false;
            p->exited = false;
            scene_mailbox_init(&p->inbox);
            const uint64_t state = scene_condition_lock();
            p->next = processes;
            processes = p;
            ++count;
            scene_condition_unlock(state);
            *pid = p->pid;
            created = true;
        } else {
            scene_files_release(&p->files);
            release(p);
        }
    }
    (void)scene_thread_preempt_enable();
    return created;
}

static _Noreturn void finish(struct scene_exit_status status) {
    (void)scene_arch_interrupts_save();
    if (scene_cpu_current()) {
        scene_panic("Process exit outside BSP");
    }
    struct process *p = current();
    if (p == 0 || p->exited || scene_space_current() != p->space) {
        scene_panic("Invalid process exit");
    }
    /* Pipe peers need EOF even when this zombie has no waiter. Drop files
     * before locking the process list. No user copies or allocation inside. */
    scene_audio_release(p->pid);
    scene_files_release(&p->files);
    const uint64_t state = scene_condition_lock();
    for (struct process *child = processes; child != 0; child = child->next) {
        scene_mailbox_forget(&child->inbox, p->pid);
        if (child->parent == p->pid) {
            child->parent = SCENE_KERNEL_PID;
            child->orphan = true;
        }
    }
    p->status = status;
    p->exited = true;
    scene_ipc_notify_exit();
    (void)scene_wait_queue_wake_all(&exits);
    scene_condition_unlock(state);
    /* No scheduling gap between the status becoming visible and EXITED. */
    scene_thread_exit_locked();
}

_Noreturn void scene_process_exit(int32_t code) {
    finish((struct scene_exit_status){.code = code});
}

_Noreturn void scene_process_fault(uint32_t vector, uint64_t error, uintptr_t address) {
    finish((struct scene_exit_status){.fault = vector + 1U, .error = error, .address = address});
}

static struct process **child_link(scene_pid pid) {
    struct process **link = &processes;
    while (*link != 0 && (*link)->pid != pid) {
        link = &(*link)->next;
    }
    return *link != 0 && (*link)->parent == scene_process_current() ? link : 0;
}

static void reap(struct process **link) {
    struct process *p = *link;
    if (!p->exited || !scene_thread_reap_process(p->thread)) {
        scene_panic("Process worker still live");
    }
    const uint64_t state = scene_condition_lock();
    *link = p->next;
    --count;
    scene_condition_unlock(state);
    release(p);
}

bool scene_process_try_wait(scene_pid pid, struct scene_exit_status *status) {
    if (scene_cpu_current() || status == 0 || !scene_thread_preempt_disable()) {
        return false;
    }
    struct process **link = child_link(pid);
    const bool ready = link != 0 && (*link)->exited;
    if (ready) {
        *status = (*link)->status;
        reap(link);
    }
    (void)scene_thread_preempt_enable();
    return ready;
}

static bool child_done(void *context) {
    struct process **link = child_link(*(const scene_pid *)context);
    return link == 0 || (*link)->exited;
}

bool scene_process_wait(scene_pid pid, struct scene_exit_status *status) {
    return !scene_cpu_current() && status != 0 && scene_thread_wait(&exits, child_done, &pid) &&
        scene_process_try_wait(pid, status);
}

int64_t scene_process_wait_user(scene_pid pid, uintptr_t address, bool block) {
    if ((block && !scene_thread_wait(&exits, child_done, &pid)) || !scene_thread_preempt_disable()) {
        return -SCENE_ECANCELED;
    }
    struct process **link = child_link(pid);
    int64_t result = link == 0 ? -SCENE_ECHILD : 0;
    if (link != 0 && (*link)->exited) {
        if (address != 0 && !scene_space_write(scene_space_current(), address,
            &(*link)->status, sizeof((*link)->status))) {
            result = -SCENE_EFAULT;
        } else {
            reap(link);
            result = (int64_t)pid;
        }
    }
    (void)scene_thread_preempt_enable();
    return result;
}

void scene_process_reap_orphans(void) {
    if (scene_cpu_current() || count == 0 || scene_process_current() != SCENE_KERNEL_PID ||
        !scene_thread_preempt_disable()) {
        return;
    }
    struct process **link = &processes;
    while (*link != 0) {
        if ((*link)->orphan && (*link)->exited) {
            reap(link);
        } else {
            link = &(*link)->next;
        }
    }
    (void)scene_thread_preempt_enable();
}
