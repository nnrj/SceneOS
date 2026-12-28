#ifndef SCENE_LIBC_ERRNO_H
#define SCENE_LIBC_ERRNO_H

/* System calls still return the negative SceneOS error directly. */
int *scene_errno_location(void);
#define errno (*scene_errno_location())

#endif
