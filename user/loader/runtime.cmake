# Bare-metal CMake has no native shared-platform rules. Invoke the configured
# ELF linker exactly as for the static programs, with explicit SONAME edges.
function(scene_dynamic_target target name)
    add_executable(${target} ${ARGN})
    target_include_directories(${target} PRIVATE include "${PROJECT_SOURCE_DIR}/include")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-ffreestanding;-fno-builtin;-fno-stack-protector;-fPIC;-ftls-model=global-dynamic;-m64;-mno-red-zone;-msse2;-mno-avx;-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion>"
        $<$<AND:$<COMPILE_LANGUAGE:C>,$<BOOL:${SCENEOS_WARNINGS_AS_ERRORS}>>:-Werror>)
    target_link_options(${target} PRIVATE --hash-style=sysv --build-id=none --no-undefined
        -zmax-page-size=0x1000 -znow -zrelro -znoexecstack)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${name}" SUFFIX ".elf"
        C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
endfunction()

function(scene_shared target identity)
    scene_dynamic_target(${target} "${identity}" ${ARGN})
    target_link_options(${target} PRIVATE -shared -soname "${identity}")
endfunction()

function(scene_pie name)
    scene_dynamic_target(scene-user-${name} "${name}" ${ARGN})
    target_link_options(scene-user-${name} PRIVATE -pie -e main --export-dynamic
        --dynamic-linker=/bin/ld-scene)
endfunction()

function(scene_needs target dependency)
    add_dependencies(${target} ${dependency})
    target_link_options(${target} PRIVATE "$<TARGET_FILE:${dependency}>")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:${dependency}>")
endfunction()

foreach(linker ld-scene pkg)
    scene_user_program(${linker})
    target_sources(scene-user-${linker} PRIVATE loader/image.c loader/dynamic.c loader/relocate.c
        loader/start.c loader/package.c loader/store.c loader/search.c)
endforeach()

scene_shared(scene-shared-c scene-c@1 arch/x86_64/runtime.asm libc/runtime.c libc/string.c
    ../common/arch/x86_64/memory.asm ../common/memory.c loader/tls.c)
target_compile_definitions(scene-shared-c PRIVATE SCENE_SHARED=1)
scene_shared(scene-shared-arithmetic scene-arithmetic@1 libc/arithmetic.c)
scene_needs(scene-shared-arithmetic scene-shared-c)
scene_pie(calc programs/calc.c)
scene_needs(scene-user-calc scene-shared-arithmetic)
scene_needs(scene-user-calc scene-shared-c)

foreach(major 1 2)
    scene_shared(scene-units-${major} scene-units@${major} units/units.c)
    target_compile_definitions(scene-units-${major} PRIVATE UNIT_VERSION=${major})
    scene_needs(scene-units-${major} scene-shared-arithmetic)
    scene_needs(scene-units-${major} scene-shared-c)
    scene_pie(units${major} units/main.c)
    target_compile_definitions(scene-user-units${major} PRIVATE UNIT_VERSION=${major})
    scene_needs(scene-user-units${major} scene-units-${major})
    scene_needs(scene-user-units${major} scene-shared-c)
endforeach()

if(SCENEOS_SHELL_SELF_TEST)
    scene_shared(scene-test-dependency test-dependency@1 loader/tests/dependency.c)
    scene_needs(scene-test-dependency scene-shared-c)
    scene_shared(scene-test-library test-library@1 loader/tests/library.c)
    scene_needs(scene-test-library scene-test-dependency)
    scene_needs(scene-test-library scene-shared-c)
    scene_pie(link_probe loader/tests/probe.c)
    scene_needs(scene-user-link_probe scene-test-library)
    scene_needs(scene-user-link_probe scene-shared-c)
endif()
