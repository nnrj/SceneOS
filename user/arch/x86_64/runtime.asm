bits 64
default rel
section .text
%ifndef SCENE_SHARED
global _start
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
%endif

; C passes (number, a, b, c, d) in RDI, RSI, RDX, RCX, R8.
global scene_raw_call
scene_raw_call:
    mov rax, rdi
    mov rdi, rsi
    mov rsi, rdx
    mov rdx, rcx
    mov r10, r8
    xor r8d, r8d
    xor r9d, r9d
    int 0x81
    ret
