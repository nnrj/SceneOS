#ifndef SCENE_ABI_H
#define SCENE_ABI_H

/* SceneOS x86-64: int 0x81, number in RAX, arguments in RDI, RSI, RDX,
 * R10, R8 and R9, result or negative error in RAX. Integer-only ABI. */
#define SCENE_SYS_EXIT 1
#define SCENE_SYS_GETPID 2
#define SCENE_SYS_YIELD 3
#define SCENE_SYS_CLOCK_NS 4

#define SCENE_ENOSYS 38

#endif
