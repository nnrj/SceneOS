bits 64
default rel
section .text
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
