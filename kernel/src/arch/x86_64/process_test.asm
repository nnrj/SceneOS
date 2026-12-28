bits 64
default rel
section .rodata
global scene_process_test_begin
global scene_process_test_end

; Every test process has the same RX code and RW mailbox addresses.
; RDI = PID, [mailbox] = requested operation.
scene_process_test_begin:
    lea rbx, [rel scene_process_test_begin]
    add rbx, 4096
    mov r12, rdi
    push r12
    std
    mov eax, 2
    int 0x81
    cld
    cmp rax, r12
    jne .failure
    mov eax, 0xffff
    int 0x81
    cmp rax, -38
    jne .failure
    mov eax, 4
    int 0x81
    mov r13, rax
    mov eax, 3
    int 0x81
    test rax, rax
    jnz .failure
    mov eax, 4
    int 0x81
    cmp rax, r13
    jb .failure
    mov eax, [rbx]
    cmp eax, 1
    je .write_code
    cmp eax, 2
    je .guard
    cmp eax, 3
    je .divide
    cmp eax, 4
    je .not_allowed
    cmp eax, 5
    je .bad_stack
    cmp eax, 6
    je .illegal
    mov [rbx + 8], r12
    ; No traps or voluntary switches until the test driver releases us.
.spin:
    inc qword [rbx + 16]
    cmp dword [rbx + 24], 0
    je .spin
    pop rdi
    cmp rdi, r12
    jne .failure
    cmp [rbx + 8], rdi
    jne .failure
    mov eax, 1
    int 0x81
.failure:
    mov edi, -1
    mov eax, 1
    int 0x81
.write_code:
    mov byte [rbx - 4096], 0
    jmp .failure
.guard:
    mov rax, [rsp - 65536]
    jmp .failure
.divide:
    xor ecx, ecx
    div ecx
    jmp .failure
.not_allowed:
    int 0x80
    jmp .failure
.bad_stack:
    mov rsp, 0x0000800000000000
    mov eax, 2
    int 0x81
    jmp .failure
.illegal:
    ud2
scene_process_test_end:
