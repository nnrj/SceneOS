#ifndef SCENE_NEWC_H
#define SCENE_NEWC_H

/* Shared by the boot index, the native writer and the media builder.
 * A stored path needs both a leading slash in VFS and a trailing NUL. */
#define SCENE_INITRAMFS_FILES 512U
#define SCENE_INITRAMFS_DIRS 256U
#define SCENE_NEWC_NAME_LIMIT 127U
#define SCENE_NEWC_LIST_LIMIT 65536U

#endif
