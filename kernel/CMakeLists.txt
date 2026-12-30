set(SCENEOS_KERNEL_SOURCES
    src/main.c
    src/boot/limine_boot.c
    src/boot/ranges.c
    src/core/block.c
    src/core/clock.c
    src/core/console.c
    src/core/elf.c
    src/fs/fat32.c
    src/fs/fat_name.c
    src/fs/fat_transaction.c
    src/fs/vfs.c
    src/core/initramfs.c
    src/core/input.c
    src/core/ipc.c
    src/core/irq.c
    src/core/log.c
    src/core/nic.c
    src/core/process.c
    src/core/program.c
    src/core/request.c
    src/core/syscall.c
    src/core/local_timer.c
    ../common/arch/x86_64/memory.asm
    ../common/memory.c
    src/core/text_input.c
    ../common/text/keymap.c
    ../common/text/utf8.c
    src/core/thread.c
    src/core/parallel.c
    src/core/timer_queue.c
    src/memory/heap.c
    src/memory/guard.c
    src/memory/physical.c
    src/memory/regions.c
    src/memory/slab.c
    src/graphics/framebuffer.c
    src/graphics/display.c
    src/drivers/input/key_state.c
    src/drivers/input/usb_hid.c
    src/core/audio.c
    src/drivers/hda.c
    src/drivers/usb.c
    src/drivers/xhci.c
    src/drivers/input/ps2_keyboard.c
    src/drivers/input/ps2_keyboard_protocol.c
    src/drivers/input/ps2_controller.c
    src/drivers/input/ps2_mouse.c
    src/drivers/input/ps2_mouse_protocol.c
    src/arch/x86_64/descriptors.c
    src/arch/x86_64/context.c
    src/arch/x86_64/exceptions.c
    src/arch/x86_64/acpi.c
    src/arch/x86_64/madt.c
    src/arch/x86_64/pci.c
    src/drivers/pci.c
    src/drivers/pci_driver.c
    src/drivers/virtio_pci.c
    src/drivers/virtio_gpu.c
    src/drivers/virgl.c
    src/drivers/ahci.c
    src/drivers/virtio_net.c
    src/drivers/virtio_rng.c
    src/drivers/e1000.c
    src/drivers/virtio_block.c
    src/arch/x86_64/ata.c
    src/arch/x86_64/apic.c
    src/arch/x86_64/hpet.c
    src/arch/x86_64/interrupts.c
    src/arch/x86_64/paging.c
    src/arch/x86_64/serial.c
    src/arch/x86_64/smp.c
    src/arch/x86_64/timer.c
    src/arch/x86_64/tsc.c
    src/arch/x86_64/descriptors.asm
    src/arch/x86_64/context.asm
    src/arch/x86_64/exceptions.asm
    src/arch/x86_64/halt.asm
    src/arch/x86_64/interrupts.asm
    src/arch/x86_64/user.asm
)

add_executable(scene-kernel ${SCENEOS_KERNEL_SOURCES})

# Record the actual order and configuration for the independent guest build.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kernel-inputs.txt"
    CONTENT "$<JOIN:$<TARGET_OBJECTS:scene-kernel>,\n>\n")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kernel-defines.txt"
    CONTENT "$<JOIN:$<TARGET_PROPERTY:scene-kernel,COMPILE_DEFINITIONS>,\n>\n")

target_include_directories(scene-kernel PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/third_party/limine"
    "${PROJECT_SOURCE_DIR}/third_party/text"
)

set_target_properties(scene-kernel PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

if(SCENEOS_EXCEPTION_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE
        SCENEOS_EXCEPTION_SELF_TEST=1
    )
endif()

if(SCENEOS_PCI_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_PCI_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/pci.c src/tests/usb.c)
endif()

if(SCENEOS_PAGE_FAULT_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE
        SCENEOS_PAGE_FAULT_SELF_TEST=1
    )
endif()

if(SCENEOS_FORCE_TSC_CLOCK)
    target_compile_definitions(scene-kernel PRIVATE
        SCENEOS_FORCE_TSC_CLOCK=1
    )
endif()

if(SCENEOS_CLOCK_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_CLOCK_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/clock.c)
endif()

if(SCENEOS_USE_LAPIC_SCHEDULER)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_USE_LAPIC_SCHEDULER=1)
endif()

if(SCENEOS_LOCAL_TIMER_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_LOCAL_TIMER_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/local_timer.c src/tests/local_dispatch.c)
endif()

if(SCENEOS_FORCE_PIC)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_FORCE_PIC=1)
endif()

if(SCENEOS_KEYBOARD_SELF_TEST)
    target_sources(scene-kernel PRIVATE src/tests/ps2_keyboard.c)
    target_compile_definitions(scene-kernel PRIVATE
        SCENEOS_KEYBOARD_SELF_TEST=1
    )
endif()

if(SCENEOS_TEXT_INPUT_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_TEXT_INPUT_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/text_input.c)
endif()

if(SCENEOS_MOUSE_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE
        SCENEOS_MOUSE_SELF_TEST=1
    )
endif()

if(SCENEOS_MOUSE_PROTOCOL_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_MOUSE_PROTOCOL_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/ps2_mouse.c)
endif()

if(SCENEOS_FORCE_BASIC_MOUSE)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_FORCE_BASIC_MOUSE=1)
elseif(SCENEOS_FORCE_WHEEL_MOUSE)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_FORCE_WHEEL_MOUSE=1)
endif()

if(SCENEOS_THREAD_SELF_TEST OR SCENEOS_THREAD_GUARD_SELF_TEST)
    target_sources(scene-kernel PRIVATE src/tests/thread.c src/arch/x86_64/thread_test.asm)
endif()

if(SCENEOS_THREAD_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_THREAD_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/thread_priority.c)
endif()

if(SCENEOS_THREAD_GUARD_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_THREAD_GUARD_SELF_TEST=1)
endif()

if(SCENEOS_THREAD_WAIT_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_THREAD_WAIT_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/thread_wait.c src/tests/thread_deadline.c
        src/tests/input_queue.c src/tests/thread_join.c)
endif()

if(SCENEOS_THREAD_IDLE_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_THREAD_IDLE_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/thread_idle.c src/tests/timer_queue.c)
endif()

if(SCENEOS_THREAD_PREEMPT_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_THREAD_PREEMPT_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/thread_preempt.c
        src/tests/preempt_memory.c src/arch/x86_64/preempt_test.asm)
endif()

if(SCENEOS_BLOCK_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_BLOCK_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/block.c src/tests/fat32.c src/tests/journal.c)
endif()

if(SCENEOS_PROGRAM_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_PROGRAM_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/program.c)
endif()

if(SCENEOS_IPC_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_IPC_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/ipc.c src/arch/x86_64/ipc_test.asm)
endif()

if(SCENEOS_PROCESS_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_PROCESS_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/process.c src/arch/x86_64/process_test.asm)
endif()

if(SCENEOS_AUDIO_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_AUDIO_SELF_TEST=1)
endif()
if(SCENEOS_NETWORK_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_NETWORK_SELF_TEST=1)
endif()
if(SCENEOS_TOOLCHAIN_SELF_TEST OR SCENEOS_PACKAGE_SELF_TEST OR SCENEOS_FILES_SELF_TEST OR SCENEOS_SHELL_SELF_TEST OR SCENEOS_AUDIO_SELF_TEST OR SCENEOS_NETWORK_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_CHECK_PROGRAM_SLABS=1)
endif()
if(SCENEOS_FILES_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_FILES_SELF_TEST=1)
endif()

if(SCENEOS_SHELL_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_SHELL_SELF_TEST=1)
endif()

if(SCENEOS_SMP_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_SMP_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/smp.c src/tests/madt.c
        src/tests/parallel.c src/tests/parallel_wait.c
        src/arch/x86_64/thread_test.asm src/arch/x86_64/parallel_test.asm)
endif()

if(SCENEOS_HEAP_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_HEAP_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/heap.c src/tests/slab.c)
endif()

if(SCENEOS_PHYSICAL_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_PHYSICAL_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/physical.c)
endif()

if(SCENEOS_SPACE_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_SPACE_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE src/tests/address_space.c)
endif()

if(SCENEOS_RING3_SELF_TEST)
    target_compile_definitions(scene-kernel PRIVATE SCENEOS_RING3_SELF_TEST=1)
    target_sources(scene-kernel PRIVATE
        src/arch/x86_64/ring3_test.c src/arch/x86_64/ring3_test.asm)
endif()

target_compile_options(scene-kernel PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-ffreestanding>
    $<$<COMPILE_LANGUAGE:C>:-fno-builtin>
    $<$<COMPILE_LANGUAGE:C>:-fno-stack-protector>
    $<$<COMPILE_LANGUAGE:C>:-fno-pic>
    $<$<COMPILE_LANGUAGE:C>:-fno-pie>
    $<$<COMPILE_LANGUAGE:C>:-fno-omit-frame-pointer>
    $<$<COMPILE_LANGUAGE:C>:-m64>
    $<$<COMPILE_LANGUAGE:C>:-mcmodel=kernel>
    $<$<COMPILE_LANGUAGE:C>:-mno-red-zone>
    $<$<COMPILE_LANGUAGE:C>:-mno-mmx>
    $<$<COMPILE_LANGUAGE:C>:-mno-80387>
    $<$<COMPILE_LANGUAGE:C>:-mno-sse>
    $<$<COMPILE_LANGUAGE:C>:-mno-sse2>
    $<$<COMPILE_LANGUAGE:C>:-Wall>
    $<$<COMPILE_LANGUAGE:C>:-Wextra>
    $<$<COMPILE_LANGUAGE:C>:-Wpedantic>
    $<$<COMPILE_LANGUAGE:C>:-Wconversion>
    $<$<COMPILE_LANGUAGE:C>:-Wshadow>
    $<$<AND:$<COMPILE_LANGUAGE:C>,$<BOOL:${SCENEOS_WARNINGS_AS_ERRORS}>>:-Werror>
)

target_link_options(scene-kernel PRIVATE
    -static
    --build-id=none
    -z
    max-page-size=0x1000
    -T
    "${CMAKE_CURRENT_SOURCE_DIR}/linker/x86_64.ld"
)

set_target_properties(scene-kernel PROPERTIES
    OUTPUT_NAME "scene-kernel"
    SUFFIX ".elf"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/linker/x86_64.ld"
)
