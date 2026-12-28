bits 64
default rel

section .text
global scene_arch_enter_user
; RDI = entry, RSI = initial RSP, RDX = first argument, RCX = user thread pointer.
; The worker's kernel stack is reused from the top on every user trap.
scene_arch_enter_user:
    cli
    ; The scheduler already restored this thread's clean x87 and SSE state.
    push qword 0x2b
    push rsi
    push qword 0x202
    push qword 0x33
    push rdi
    mov ax, 0x2b
    mov ds, ax
    mov es, ax
    mov rdi, rdx
    xor eax, eax
    mov fs, ax
    mov gs, ax
    ; A null selector alone need not reset the hidden base.
    mov rax, rcx
    mov rdx, rcx
    shr rdx, 32
    mov ecx, 0xc0000100
    wrmsr
    xor eax, eax
    xor edx, edx
    inc ecx
    wrmsr
    xor ebx, ebx
    xor ecx, ecx
    xor ebp, ebp
    xor esi, esi
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    iretq
