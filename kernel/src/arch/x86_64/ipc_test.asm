bits 64
default rel
section .rodata
global scene_ipc_test_begin
global scene_ipc_test_end

%macro expect 1
    cmp rax, %1
    jne fail
%endmacro

; Data +0 peer PID, +8 role, +16 scenario, +24 phase, +32 release.
; The kernel only coordinates the two peers. All payload traffic uses int 81h.
scene_ipc_test_begin:
    lea rbx, [rel scene_ipc_test_begin]
    add rbx, 4096
    mov r12, [rbx]
    mov r13, [rbx + 16]
    lea r14, [rbx + 4096 - 4]     ; payload straddles two pages
    sub rsp, 256
    cmp qword [rbx + 8], 0
    jne receiver

    mov rdi, r12
    mov rsi, r14
    mov edx, 8
    xor r10d, r10d
    mov eax, 5
    int 0x81
    expect -13                     ; unrelated process
    mov esi, 1
    mov eax, 7
    int 0x81
    expect 0                       ; allow the reply
    mov qword [rbx + 24], 1
.wait_permission:
    cmp qword [rbx + 32], 0
    je .wait_permission
    lea rsi, [rbx + 8192 - 4]
    mov eax, 5
    int 0x81
    expect -14
    mov rsi, r14
    mov edx, 129
    mov eax, 5
    int 0x81
    expect -90
    mov edx, 8
    mov qword [r14], 1
.fill:
    mov eax, 5
    int 0x81
    expect 8
    inc qword [r14]
    cmp qword [r14], 9
    jne .fill
    mov eax, 5
    int 0x81
    expect -11                     ; full nonblocking
    mov r10d, 1
    mov eax, 5
    int 0x81
    expect -110                    ; expired deadline
    mov r10, -1
    mov eax, 5
    int 0x81
    cmp r13, 1
    je .revoked
    cmp r13, 2
    je .gone
    expect 8
    mov rdi, rsp
    mov rsi, -1
    mov eax, 6
    int 0x81
    expect 1
    cmp [rsp], r12
    jne fail
    cmp qword [rsp + 16], 9
    jne fail
    jmp success
.revoked:
    expect -13
    mov qword [rbx + 24], 2
    jmp success
.gone:
    expect -3
    jmp success

receiver:
.wait_grant:
    cmp qword [rbx + 32], 0
    je .wait_grant
    mov rdi, rsp
    xor esi, esi
    mov eax, 6
    int 0x81
    expect -11
    mov eax, 4
    int 0x81
    lea rsi, [rax + 20000000]
    mov eax, 6
    int 0x81
    expect -110
    mov rdi, r12
    mov esi, 1
    mov eax, 7
    int 0x81
    expect 0
    mov qword [rbx + 24], 1
.wait_full:
    cmp qword [rbx + 32], 2
    jb .wait_full
    cmp r13, 1
    je .revoke
    cmp r13, 2
    je success
    lea rdi, [rbx + 8192 - 8]
    xor esi, esi
    mov eax, 6
    int 0x81
    expect -14
    cmp qword [rbx + 8192 - 8], 0
    jne fail
    mov r15d, 1
.drain:
    mov rdi, r14
    mov rsi, -1
    mov eax, 6
    int 0x81
    expect 8
    cmp [r14], r12
    jne fail
    cmp qword [r14 + 8], 8
    jne fail
    cmp [r14 + 16], r15
    jne fail
    cmp qword [r14 + 136], 0
    jne fail
    inc r15
    cmp r15, 10
    jne .drain
    mov rdi, r12
    lea rsi, [r14 + 16]
    mov edx, 1
    xor r10d, r10d
    mov eax, 5
    int 0x81
    expect 1
    jmp success
.revoke:
    mov rdi, r12
    xor esi, esi
    mov eax, 7
    int 0x81
    expect 0
.wait_ack:
    cmp qword [rbx + 32], 3
    jb .wait_ack
success:
    xor edi, edi
    jmp finish
fail:
    mov edi, -1
finish:
    mov eax, 1
    int 0x81
    ud2
scene_ipc_test_end:
