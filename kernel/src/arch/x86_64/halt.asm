bits 64
section .text

global scene_arch_enable_and_wait
scene_arch_enable_and_wait:
    ; Enter with IF clear. Keep HLT in the STI interrupt shadow so that an
    ; IRQ pending after the final ready check cannot be lost before sleep.
    sti
    hlt
    ret

global scene_arch_halt_forever

scene_arch_halt_forever:
    cli
.halt:
    hlt
    jmp .halt

