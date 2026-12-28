bits 64
default rel

section .text
global scene_ring3_enter
global scene_ring3_finish
extern scene_thread_exit

; This test consumes a disposable worker. Nothing on its old kernel stack
; needs to survive the first interrupt through TSS.RSP0.
; RDI = code, RSI = user stack top, RDX = worker ID.
scene_ring3_enter:
    cli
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

; A fixed kernel-only destination selected by the final test trap. The
; interrupt return supplies a fresh aligned kernel RSP and keeps IF clear.
scene_ring3_finish:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    cld
    sti
    call scene_thread_exit
    ud2

; Only this position-independent byte range is copied to the RX user page.
section .rodata
global scene_ring3_begin
global scene_ring3_reply
global scene_ring3_write
global scene_ring3_read
global scene_ring3_guard
global scene_ring3_jump
global scene_ring3_resume
global scene_ring3_done
global scene_ring3_end
scene_ring3_begin:
    push rdi
    mov eax, 1
    mov r8d, 0x12345678
    int 0x80
scene_ring3_reply:
    cmp rax, 0x53434e45
    jne scene_ring3_done
.wait_tick:
    mov ecx, 64
.delay:
    pause
    loop .delay
    mov eax, 3
    int 0x80
global scene_ring3_poll
scene_ring3_poll:
    test eax, eax
    jz scene_ring3_reply.wait_tick
    cmp eax, 1
    jne scene_ring3_done
    ; Each expected fault resumes only at the next kernel-known label.
    ; Fallthrough, or execution on the stack, must fail the test.
    lea rax, [rel scene_ring3_begin]
scene_ring3_write:
    mov byte [rax], 0
    ud2
scene_ring3_read:
    mov ecx, [rax + 6 * 4096]
    ud2
scene_ring3_guard:
    mov ecx, [rsp - 4096]
    ud2
scene_ring3_jump:
    lea rdx, [rsp - 8]
    mov word [rdx], 0x0b0f
    jmp rdx
scene_ring3_resume:
    pop rsi
    mov eax, 2
    int 0x80
scene_ring3_done:
    ud2
scene_ring3_end:
