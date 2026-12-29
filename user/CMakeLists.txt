set(USER_LINKER "${CMAKE_CURRENT_SOURCE_DIR}/x86_64.ld")

add_library(scene-libc OBJECT arch/x86_64/runtime.asm libc/runtime.c libc/string.c
    ../common/arch/x86_64/memory.asm ../common/memory.c)
target_include_directories(scene-libc PUBLIC include "${PROJECT_SOURCE_DIR}/include")
set_target_properties(scene-libc PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_compile_options(scene-libc PUBLIC
    "$<$<COMPILE_LANGUAGE:C>:-ffreestanding;-fno-builtin;-fno-stack-protector;-fno-pic;-fno-pie;-ftls-model=local-exec;-m64;-mno-red-zone;-msse2;-mno-avx;-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion>"
    $<$<AND:$<COMPILE_LANGUAGE:C>,$<BOOL:${SCENEOS_WARNINGS_AS_ERRORS}>>:-Werror>
)

function(scene_user_program name)
    add_executable(scene-user-${name} programs/${name}.c)
    target_link_libraries(scene-user-${name} PRIVATE scene-libc)
    target_link_options(scene-user-${name} PRIVATE
        -static --build-id=none -z max-page-size=0x1000 -T "${USER_LINKER}")
    set_target_properties(scene-user-${name} PROPERTIES
        OUTPUT_NAME "${name}" SUFFIX ".elf" LINK_DEPENDS "${USER_LINKER}"
        C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
endfunction()

scene_user_program(init)
scene_user_program(echo)
scene_user_program(sh)
scene_user_program(cat)
scene_user_program(ls)
scene_user_program(lspci)
scene_user_program(cpu)
scene_user_program(play)
scene_user_program(pwd)
scene_user_program(upper)
scene_user_program(wc)
scene_user_program(sleep)
scene_user_program(calc)
target_sources(scene-user-calc PRIVATE libc/arithmetic.c)
scene_user_program(mkdir)
scene_user_program(rmdir)
scene_user_program(rm)
scene_user_program(cp)
target_sources(scene-user-cp PRIVATE libc/copy.c)
scene_user_program(mv)
scene_user_program(desktop)
target_sources(scene-user-desktop PRIVATE desktop/windows.c desktop/launcher.c
    desktop/clipboard.c desktop/drag.c desktop/preferences.c desktop/output.c
    desktop/codepoint.c graphics/draw.c graphics/cells.c graphics/pinyin.c graphics/phrases.c
    ../common/text/keymap.c)
scene_user_program(terminal)
target_sources(scene-user-terminal PRIVATE graphics/cells.c graphics/text_run.c graphics/joining.c graphics/bidi.c)
scene_user_program(counter)
scene_user_program(calculator)
target_sources(scene-user-calculator PRIVATE libc/arithmetic.c)
scene_user_program(browse)
target_sources(scene-user-browse PRIVATE browser/text.c browser/view.c
    libc/copy.c graphics/cells.c graphics/text_run.c graphics/joining.c graphics/bidi.c)
scene_user_program(settings)
target_sources(scene-user-settings PRIVATE libc/theme.c)
foreach(app desktop terminal browse)
    target_sources(scene-user-${app} PRIVATE graphics/unicode.c)
endforeach()
foreach(app desktop terminal counter calculator browse)
    target_sources(scene-user-${app} PRIVATE libc/theme.c libc/clipboard.c ../common/text/utf8.c)
endforeach()
if(SCENEOS_AUDIO_SELF_TEST)
    scene_user_program(audio_test)
    target_compile_definitions(scene-user-init PRIVATE SCENEOS_AUDIO_SELF_TEST=1)
endif()
if(SCENEOS_SHELL_SELF_TEST)
    scene_user_program(commands)
    target_sources(scene-user-commands PRIVATE programs/stream_test.c programs/request_test.c)
    target_compile_definitions(scene-user-init PRIVATE SCENEOS_SHELL_SELF_TEST=1)
endif()
if(SCENEOS_FILES_SELF_TEST)
    scene_user_program(files)
    target_sources(scene-user-files PRIVATE libc/copy.c libc/theme.c browser/text.c
        graphics/cells.c graphics/unicode.c graphics/text_run.c graphics/joining.c
        graphics/bidi.c ../common/text/utf8.c)
    target_compile_definitions(scene-user-init PRIVATE SCENEOS_FILES_SELF_TEST=1)
endif()
if(SCENEOS_PROGRAM_SELF_TEST)
    scene_user_program(lifecycle)
    target_sources(scene-user-desktop PRIVATE graphics/conformance.c graphics/bidi.c graphics/bidi_test.c)
    target_compile_definitions(scene-user-desktop PRIVATE SCENEOS_PROGRAM_SELF_TEST=1)
    target_compile_definitions(scene-user-terminal PRIVATE SCENEOS_PROGRAM_SELF_TEST=1)
endif()
