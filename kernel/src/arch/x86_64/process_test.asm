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
    mov rax, [fs:0]
    cmp rax, [rbx + 56]
    jne .failure
    mov [fs:8], r12
    ; A non-null GS selector on alternating workers must also survive.
    xor eax, eax
    test r12b, 1
    jz .set_gs
    mov ax, 0x2b
.set_gs:
    mov gs, ax
    mov [rbx + 44], ax
    ; No register contents from a prior owner, including empty x87/MMX
    ; data slots and both halves of XMM0..15. Ignore reserved image bytes.
    fxsave64 [rbx + 512]
    cmp word [rbx + 512], 0x037f
    jne .failure
    cmp dword [rbx + 514], 0
    jne .failure
    cmp dword [rbx + 536], 0x1f80
    jne .failure
    xor ecx, ecx
.clean:
    cmp qword [rbx + 544 + rcx], 0
    jne .failure
    cmp word [rbx + 552 + rcx], 0
    jne .failure
    cmp ecx, 128
    jb .next
    cmp qword [rbx + 552 + rcx], 0
    jne .failure
.next:
    add ecx, 16
    cmp ecx, 384
    jb .clean
    ; MMX aliases the x87 data registers. Exercise it before using x87.
    movq mm7, r12
    mov eax, 3
    int 0x81
    movq rax, mm7
    emms
    cmp rax, r12
    jne .failure
    mov r14d, r12d
    and r14d, 3
    shl r14d, 10
    or r14d, 0x037f
    mov [rbx + 32], r14w
    fldcw [rbx + 32]
    fild qword [rsp]
    mov r15d, r12d
    and r15d, 3
    shl r15d, 13
    or r15d, 0x1f80
    mov [rbx + 36], r15d
    ldmxcsr [rbx + 36]
%assign i 0
%rep 16
    lea rax, [r12 + i * 256]
    movq xmm%+i, rax
    punpcklqdq xmm%+i, xmm%+i
%assign i i+1
%endrep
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
    call .check_fx
    cmp dword [rbx], 0
    je .busy
    xor esi, esi
    xor edx, edx
    xor r10d, r10d
    xor r8d, r8d
    xor r9d, r9d
    mov edi, 1
    mov eax, 43
    int 0x81
    test eax, 1
    jz .failure
    cmp dword [rbx], 12
    je .visit_cpus
    ; Fault on an AP whenever one is schedulable. Do not let the service
    ; handoff overwrite the faulting CPU's CR2, MXCSR or exception frame.
    and eax, -2
    jz .select_fault
    mov edi, eax
    call .pin
    xor edi, edi
    mov eax, 43
    int 0x81
    test rax, rax
    jz .failure
.select_fault:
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
    cmp eax, 7
    je .x87_fault
    cmp eax, 8
    je .simd_fault
    cmp eax, 9
    je .bad_mxcsr
    cmp eax, 10
    je .xgetbv
    cmp eax, 11
    je .misaligned_fx
    jmp .failure
.busy:
    mov [rbx + 8], r12
    ; No traps or voluntary switches until the test driver releases us.
.spin:
    inc qword [rbx + 16]
    cmp dword [rbx + 24], 0
    je .spin
    call .check_fx
    pop rdi
    cmp rdi, r12
    jne .failure
    cmp [rbx + 8], rdi
    jne .failure
    mov eax, 1
    int 0x81
.pin:
    mov eax, 44
    int 0x81
    test rax, rax
    jnz .failure
    call .check_fx
    ret
.visit_cpus:
    mov r13d, eax
.visit:
    bsf ebp, r13d
    btr r13d, ebp
    xor edi, edi
    bts edi, ebp
    call .pin
    mov edi, 2
    mov eax, 43
    int 0x81
    xor ecx, ecx
    bts ecx, ebp
    cmp rax, rcx
    jne .failure
    call .check_cpu
    ; Repeat the mask update to force a BSP service round trip even when
    ; identity and yield are local to the executing AP.
    xor edi, edi
    bts edi, ebp
    call .pin
    call .check_cpu
    mov eax, 2
    int 0x81
    cmp rax, r12
    jne .failure
    call .check_cpu
    mov eax, 3
    int 0x81
    test rax, rax
    jnz .failure
    call .check_cpu
    cmp ebp, 1
    jne .advance
    ; Stay on an AP past a complete time slice without a service round trip.
    mov eax, 4
    int 0x81
    lea r11, [rax + 50000000]
.delay:
    mov eax, 4
    int 0x81
    cmp rax, r11
    jb .delay
    call .check_cpu
.advance:
    test r13d, r13d
    jnz .visit
    mov rdi, r12
    mov eax, 1
    int 0x81
.check_cpu:
    xor edi, edi
    mov eax, 43
    int 0x81
    cmp rax, rbp
    jne .failure
    jmp .check_fx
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
.x87_fault:
    mov word [rbx + 32], 0x037b
    fldcw [rbx + 32]
    fld1
    fldz
    fdivp st1, st0
    fwait
    jmp .failure
.simd_fault:
    mov dword [rbx + 36], 0x1d80
    ldmxcsr [rbx + 36]
    cvtsi2sd xmm1, r12
    pxor xmm0, xmm0
    divsd xmm1, xmm0
    ; Some software emulators compute +Inf with ZE set despite ZM clear.
    ; Report only this exact result to the host, never a general fault skip.
    stmxcsr [rbx + 36]
    cmp dword [rbx + 36], 0x1d84
    jne .failure
    movq rax, xmm1
    mov rcx, 0x7ff0000000000000
    cmp rax, rcx
    jne .failure
    mov edi, 0x584d
    mov eax, 1
    int 0x81
.bad_mxcsr:
    mov dword [rbx + 36], 0x80000000
    ldmxcsr [rbx + 36]
    stmxcsr [rbx + 40]
    mov dword [rbx + 36], 0x1f80
    ldmxcsr [rbx + 36]
    cmp dword [rbx + 40], 0x80000000
    jne .failure
    mov edi, 0x4750
    mov eax, 1
    int 0x81
.xgetbv:
    xor ecx, ecx
    xgetbv
    jmp .failure
.misaligned_fx:
    fxsave64 [rbx + 513]
    jmp .failure
.check_fx:
    mov rax, [fs:0]
    cmp rax, [rbx + 56]
    jne .failure
    cmp [fs:8], r12
    jne .failure
    mov ax, gs
    cmp ax, [rbx + 44]
    jne .failure
    fxsave64 [rbx + 512]
    cmp [rbx + 512], r14w
    jne .failure
    cmp [rbx + 536], r15d
    jne .failure
    fld st0
    fistp qword [rbx + 48]
    cmp [rbx + 48], r12
    jne .failure
    mov rax, r12
    xor ecx, ecx
.xmm:
    cmp [rbx + 672 + rcx], rax
    jne .failure
    cmp [rbx + 680 + rcx], rax
    jne .failure
    add rax, 256
    add ecx, 16
    cmp ecx, 256
    jb .xmm
    ret
scene_process_test_end:
