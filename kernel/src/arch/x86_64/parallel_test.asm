bits 64
default rel
section .text
extern scene_thread_set_affinity
extern scene_thread_yield

; Kernel C is built with general registers only. Carry a unique value in an
; XMM register through both a migration and a voluntary switch.
global scene_test_parallel_fx
scene_test_parallel_fx:
    push rdi
    movq xmm12, rdi
    mov edi, esi
    call scene_thread_set_affinity
    test al, al
    jz .out
    call scene_thread_yield
    test al, al
    jz .out
    movq rdx, xmm12
    cmp rdx, [rsp]
    sete al
.out:
    pop rdi
    ret
