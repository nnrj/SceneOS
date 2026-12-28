bits 64
default rel

section .text
global scene_arch_swap_stacks
scene_arch_swap_stacks:
    ; System V call boundary: caller-saved GPRs are already the caller's
    ; responsibility. IF is clear and the scheduler already selected CR3.
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    ; Kernel C, traps and copy routines use only GPRs. Switch the complete
    ; x87/MMX/SSE state eagerly, including when leaving a faulting process.
    fxsave64 [rdi + 16]
    ; Clear pending x87 exceptions and stale x87 pointers even on processors
    ; that omit pointer loads when no exception is pending.
    fninit
    fxrstor64 [rsi + 16]
    mov [rdi], rsp
    mov rsp, [rsi]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
