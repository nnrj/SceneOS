bits 64
default rel
section .text
global _start
global scene_call
global memcpy
extern main
extern _Exit
_start:
    xor ebp, ebp
    mov rdi, [rsp]
    lea rsi, [rsp + 8]
    call main
    mov edi, eax
    call _Exit
    ud2

; C passes (number, a, b, c, d) in RDI, RSI, RDX, RCX, R8.
scene_call:
    mov rax, rdi
    mov rdi, rsi
    mov rsi, rdx
    mov rdx, rcx
    mov r10, r8
    xor r8d, r8d
    xor r9d, r9d
    int 0x81
    ret

; Integer-only copies, including unaligned rows and partial words.
memcpy:
    mov rax, rdi
    mov rcx, rdx
    shr rcx, 3
    rep movsq
    mov ecx, edx
    and ecx, 7
    rep movsb
    ret
