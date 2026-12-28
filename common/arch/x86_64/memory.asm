bits 64
default rel
section .text
global memcpy
global memset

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

; SysV AMD64, DF clear on entry. Only the low byte of the value is used.
memset:
    mov r8, rdi
    mov eax, esi
    mov rcx, rdx
    rep stosb
    mov rax, r8
    ret
