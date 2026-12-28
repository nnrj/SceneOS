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
    mov [rdi], rsp
    mov rsp, [rsi]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
