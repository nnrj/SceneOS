bits 64
default rel

section .text
global scene_test_preempt_registers

; Spin without calls until the other worker publishes this round. Include
; volatile GPRs in the canaries, since a timer IRQ can land between any two
; instructions. Use the peer address as a worker-specific seed.
%macro SEED 2
    mov %1, %2
    xor %1, rdi
%endmacro

%macro VERIFY 2
    xor %1, rdi
    cmp %1, %2
    jne .failed
%endmacro

; bool (peer in RDI, round in RSI, own progress in RDX)
scene_test_preempt_registers:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    push rdi
    push rsi
    push rdx
    push rsp
    SEED rax, 0x10101
    SEED rbx, 0x20202
    SEED rcx, 0x30303
    SEED rbp, 0x40404
    SEED r8,  0x50505
    SEED r9,  0x60606
    SEED r10, 0x70707
    SEED r11, 0x80808
    SEED r12, 0x90909
    SEED r13, 0xa0a0a
    SEED r14, 0xb0b0b
    SEED r15, 0xc0c0c
    mov [rdx], rsi
.spin:
    stc
    pause
    jnc .failed
    cmp [rdi], rsi
    jb .spin
    cmp rdi, [rsp + 24]
    jne .failed
    cmp rsi, [rsp + 16]
    jne .failed
    cmp rdx, [rsp + 8]
    jne .failed
    VERIFY rax, 0x10101
    VERIFY rbx, 0x20202
    VERIFY rcx, 0x30303
    VERIFY rbp, 0x40404
    VERIFY r8,  0x50505
    VERIFY r9,  0x60606
    VERIFY r10, 0x70707
    VERIFY r11, 0x80808
    VERIFY r12, 0x90909
    VERIFY r13, 0xa0a0a
    VERIFY r14, 0xb0b0b
    VERIFY r15, 0xc0c0c
    lea rax, [rsp + 8]
    cmp rax, [rsp]
    jne .failed
    mov eax, 1
    jmp .restore
.failed:
    xor eax, eax
.restore:
    add rsp, 32
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
