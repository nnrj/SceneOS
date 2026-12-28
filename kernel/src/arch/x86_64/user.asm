bits 64
default rel

section .text
global scene_arch_enter_user
; RDI = entry, RSI = initial RSP, RDX = first argument.
; The worker's kernel stack is reused from the top on every user trap.
scene_arch_enter_user:
    cli
    ; The current ABI is integer-only. Trap FP/SIMD instead of exposing
    ; another context's register file until there is an extended-state owner.
    mov rax, cr0
    or rax, 8
    mov cr0, rax
    ; No user TLS bases are switched yet. Keep FSGSBASE disabled.
    mov rax, cr4
    btr rax, 16
    mov cr4, rax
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
    xor edx, edx
    mov ecx, 0xc0000100
    wrmsr
    inc ecx
    wrmsr
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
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
