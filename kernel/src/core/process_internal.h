#ifndef SCENE_PROCESS_INTERNAL_H
#define SCENE_PROCESS_INTERNAL_H

#include <stdint.h>
#include <scene/process.h>

/* Non-IST user exception on the owning worker stack with IF clear. */
_Noreturn void scene_process_fault(uint32_t vector, uint64_t error, uintptr_t address);
int64_t scene_process_wait_user(scene_pid pid, uintptr_t address, bool block);
int64_t scene_process_memory(uint64_t number, uintptr_t value);
int64_t scene_process_link(uint64_t mode, uintptr_t address, size_t length);
/* One lookup checks both the user context and its immutable profile. */
bool scene_process_authorized(uint64_t number, uint64_t operation);
bool scene_syscall_local(uint64_t number, uint64_t first);
int64_t scene_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c,
    uint64_t d, uint64_t e, uint64_t f);

#endif
