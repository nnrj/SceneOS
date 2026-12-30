#ifndef SCENE_ABI_H
#define SCENE_ABI_H

#include <stdint.h>

/* SceneOS x86-64: int 0x81, number in RAX, arguments in RDI, RSI, RDX,
 * R10, R8 and R9, result or negative error in RAX. Integer-only ABI. */
#define SCENE_SYS_EXIT 1
#define SCENE_SYS_GETPID 2
#define SCENE_SYS_YIELD 3
#define SCENE_SYS_CLOCK_NS 4
#define SCENE_SYS_SEND 5
#define SCENE_SYS_RECEIVE 6
#define SCENE_SYS_ALLOW_SENDER 7
#define SCENE_SYS_SPAWN 8
#define SCENE_SYS_WAIT 9
#define SCENE_SYS_WRITE 10
#define SCENE_SYS_GETPPID 11
#define SCENE_SYS_OPEN 12
#define SCENE_SYS_READ 13
#define SCENE_SYS_CLOSE 14
#define SCENE_SYS_SEEK 15
#define SCENE_SYS_LIST 16
#define SCENE_SYS_CHDIR 17
#define SCENE_SYS_GETCWD 18
#define SCENE_SYS_DUP2 19
#define SCENE_SYS_PIPE 20
#define SCENE_SYS_SPAWN_IO 21
#define SCENE_SYS_POLL 22
#define SCENE_SYS_DISPLAY 23
#define SCENE_SYS_PRESENT 24
#define SCENE_SYS_INPUT 25
#define SCENE_SYS_TRY_WAIT 26
#define SCENE_SYS_WINDOW_PARENT 27
#define SCENE_SYS_INPUT_RAW 28
#define SCENE_SYS_SLEEP_UNTIL 29
#define SCENE_SYS_MKDIR 30
#define SCENE_SYS_UNLINK 31
#define SCENE_SYS_RMDIR 32
#define SCENE_SYS_STAT 33
#define SCENE_SYS_RENAME 34
#define SCENE_SYS_PUBLISH 35
#define SCENE_SYS_LIST_EX 36
#define SCENE_SYS_MAP_ANON 37
#define SCENE_SYS_UNMAP 38
#define SCENE_SYS_FS_REVISION 39
#define SCENE_SYS_FS_GUARDED 40
#define SCENE_SYS_DIR_INDEX 41
#define SCENE_SYS_PCI_INFO 42
#define SCENE_SYS_CPU 43
#define SCENE_SYS_AFFINITY 44
#define SCENE_SYS_AUDIO 45
#define SCENE_SYS_REQUEST 46
#define SCENE_SYS_SERVICE 47
#define SCENE_SYS_NIC 48
#define SCENE_SYS_RANDOM 49
#define SCENE_SYS_LINK 50
#define SCENE_SYS_ABI 51
#define SCENE_SYS_DIR_REVISION 52
#define SCENE_SYS_PRESENT_SCALED 53
#define SCENE_SYS_COMPOSE 54
#define SCENE_SYS_PROJECT 55

/* Architecture ABI family, independent of the SceneOS release number. */
#define SCENE_ABI_LAST_CALL SCENE_SYS_PROJECT
#define SCENE_ABI_MAJOR 1U
#define SCENE_ABI_MINOR 1U
#define SCENE_ABI_MACHINE 62U
struct scene_abi_info {
    uint16_t major, minor, machine, reserved;
    uint32_t bytes, page_size;
    uint64_t calls[2]; /* Call N uses bit N%64 of calls[N/64]. Bit 0 is reserved. */
};
_Static_assert(sizeof(struct scene_abi_info) == 32U, "ABI discovery layout");
#define SCENE_LINK_FINISH 0U
#define SCENE_LINK_READ 1U
#define SCENE_LINK_EXEC 2U
#define SCENE_INTERPRETER "/bin/ld-scene"
#define SCENE_RANDOM_MAX 256U

#define SCENE_SERVICE_NETWORK 1U
#define SCENE_SERVICE_AUTOMATION 2U
#define SCENE_SERVICE_INIT 3U
#define SCENE_SERVICE_DESKTOP 4U
#define SCENE_NET_VIRTIO 1U
#define SCENE_NET_E1000 2U
#define SCENE_FRAME_MAX 1514U
#define SCENE_NIC_INFO 0U
#define SCENE_NIC_RECEIVE 1U
#define SCENE_NIC_TRANSMIT 2U
#define SCENE_NIC_ALIVE 3U

struct scene_nic_info {
    uint8_t mac[6], kind, link;
    uint64_t received, transmitted, drops, interrupts;
};
_Static_assert(sizeof(struct scene_nic_info) == 40, "Network device ABI changed");

#define SCENE_REQUEST_CALL 0U
#define SCENE_REQUEST_NEXT 1U
#define SCENE_REQUEST_REPLY 2U
#define SCENE_REQUEST_PEER 3U
#define SCENE_REQUEST_PARENT 4U
#define SCENE_REQUEST_ALIVE 5U
#define SCENE_REQUEST_MAX 2048U

struct scene_request {
    uint64_t token, sender, deadline;
    uint32_t size, reserved;
    uint8_t bytes[SCENE_REQUEST_MAX];
};
_Static_assert(sizeof(struct scene_request) == 2080, "Service request ABI changed");

/* One stream per process. WRITE counts pairs of signed little-endian samples. */
#define SCENE_AUDIO_RATE 48000U
#define SCENE_AUDIO_MAX_FRAMES 1024U
#define SCENE_AUDIO_OPEN 0U
#define SCENE_AUDIO_WRITE 1U
#define SCENE_AUDIO_VOLUME 2U
#define SCENE_AUDIO_DRAIN 3U
#define SCENE_AUDIO_CLOSE 4U

/* CPU returns one nonnegative scalar. AFFINITY changes only the caller. */
#define SCENE_CPU_CURRENT 0U
#define SCENE_CPU_AVAILABLE 1U
#define SCENE_CPU_AFFINITY 2U

/* Immutable boot inventory. No configuration-space or BAR addresses. */
#define SCENE_PCI_HAS_MSI 1U
#define SCENE_PCI_HAS_MSIX 2U
#define SCENE_PCI_EXPRESS 4U
#define SCENE_PCI_BAD_LAYOUT 8U
struct scene_pci_info {
    uint16_t segment, vendor, device;
    uint8_t bus, slot, function;
    uint8_t class_code, subclass, interface, revision;
    uint8_t header, flags, interrupt_pin;
};
_Static_assert(sizeof(struct scene_pci_info) == 16U, "PCI inventory ABI changed");

/* Zeroed private RW/NX pages. Only the returned base can release a region. */
#define SCENE_REGION_MAX (16U * 1024U * 1024U)
#define SCENE_REGION_BUDGET (32U * 1024U * 1024U)
#define SCENE_REGION_COUNT 32U

#define SCENE_FILE_REGULAR 1U
#define SCENE_FILE_DIRECTORY 2U
#define SCENE_FILE_READ_ONLY 1U
#define SCENE_FILE_EXECUTABLE 2U
struct scene_stat {
    uint64_t size;
    uint32_t type;
    uint32_t flags;
};
_Static_assert(sizeof(struct scene_stat) == 16U, "File metadata ABI changed");

struct scene_display_mode {
    uint32_t width;
    uint32_t height;
};

/* COMPOSE uses a base rectangle followed by straight-alpha overlays.
 * Coordinates are logical and each overlay is clipped by the caller. */
#define SCENE_LAYER_MAX 12U
struct scene_blit {
    uint64_t pixels;
    uint32_t stride;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t reserved;
};

/* PROJECT draws opaque upright planes between a base and pointer overlay.
 * In camera coordinates (x,y,d) projects to (x/d,y/d) in [-1,1]. */
struct scene_plane {
    struct scene_blit image;
    int32_t left, right, top, bottom;
    uint32_t left_depth, right_depth;
};

#define SCENE_EVENT_KEY 1U
#define SCENE_EVENT_POINTER 2U
#define SCENE_EVENT_KEYCODE 3U
#define SCENE_RAW_PRESSED 1U
#define SCENE_RAW_REPEAT 2U
#define SCENE_RAW_GAP 4U /* First primary event accepted after FIFO overflow. */
#define SCENE_RAW_ABSOLUTE 8U /* POINTER dx/dy are framebuffer pixel coordinates. */
#define SCENE_INPUT_ACCEPT_ABSOLUTE 1U /* INPUT_RAW third argument, zero keeps relative input. */
#define SCENE_BUTTON_LEFT 1U
#define SCENE_BUTTON_RIGHT 2U
#define SCENE_BUTTON_MIDDLE 4U
#define SCENE_BUTTON_SIDE 8U
#define SCENE_BUTTON_EXTRA 16U
#define SCENE_SPECIAL_LEFT 0x110000U
#define SCENE_SPECIAL_RIGHT 0x110001U
#define SCENE_SPECIAL_UP 0x110002U
#define SCENE_SPECIAL_DOWN 0x110003U
#define SCENE_SPECIAL_DELETE 0x110004U
#define SCENE_SPECIAL_HOME 0x110005U
#define SCENE_SPECIAL_END 0x110006U
#define SCENE_SPECIAL_PAGE_UP 0x110007U
#define SCENE_SPECIAL_PAGE_DOWN 0x110008U
#define SCENE_SPECIAL_RENAME 0x110009U
#define SCENE_SPECIAL_REFRESH 0x11000aU

struct scene_event {
    uint32_t type;
    union {
        uint32_t key;
        int32_t horizontal; /* Pointer event, positive to the right. */
    };
    int32_t dx;
    int32_t dy;
    int32_t wheel;
    uint32_t buttons;
    uint32_t changed;
    uint32_t modifiers;
};
_Static_assert(sizeof(struct scene_event) == 32U, "INPUT event ABI changed");

/* The event key is a position from scene/keys.h for KEYCODE events.
 * No kernel-private padding, pointer or enum representation crosses here. */
struct scene_raw_event {
    struct scene_event event;
    uint64_t sequence;
    uint64_t dropped;
    uint32_t flags;
    uint32_t reserved;
};
_Static_assert(sizeof(struct scene_raw_event) == 56U, "Raw input event ABI changed");

#define SCENE_POLL_READ 1U
#define SCENE_POLL_WRITE 2U
#define SCENE_POLL_HUP 4U

#define SCENE_FD_MAX 16U
#define SCENE_NAME_MAX 128U
#define SCENE_FILENAME_CAP 766U
#define SCENE_PATH_CAP 1024U
#define SCENE_O_RDONLY 0U
#define SCENE_O_WRONLY 1U
#define SCENE_O_RDWR 2U
#define SCENE_O_CREAT 4U
#define SCENE_O_TRUNC 8U
#define SCENE_O_APPEND 16U
#define SCENE_O_EXCL 32U
#define SCENE_O_PRIVATE 64U
#define SCENE_O_STABLE 128U /* Read-only descriptor excluding concurrent writers. */
#define SCENE_O_TRACK_REVISION 256U /* Private staging or an existing O_RDWR file. */
#define SCENE_SEEK_SET 0U
#define SCENE_SEEK_CUR 1U
#define SCENE_SEEK_END 2U

#define SCENE_ARG_MAX 16U
#define SCENE_ARG_LENGTH SCENE_PATH_CAP
struct scene_exit_status {
    int32_t code;
    uint32_t fault; /* Zero for exit, otherwise vector + 1 (including #DE). */
    uint64_t error;
    uintptr_t address; /* CR2 for #PF, otherwise faulting instruction. */
};

#define SCENE_MESSAGE_MAX 128U
struct scene_message {
    uint64_t sender;
    uint64_t size;
    uint8_t bytes[SCENE_MESSAGE_MAX];
};

#define SCENE_ENOENT 2
#define SCENE_ESRCH 3
#define SCENE_EIO 5
#define SCENE_E2BIG 7
#define SCENE_ENOEXEC 8
#define SCENE_EBADF 9
#define SCENE_ECHILD 10
#define SCENE_EAGAIN 11
#define SCENE_ENOMEM 12
#define SCENE_EACCES 13
#define SCENE_EFAULT 14
#define SCENE_EBUSY 16
#define SCENE_EEXIST 17
#define SCENE_ENODEV 19
#define SCENE_ENOTDIR 20
#define SCENE_EISDIR 21
#define SCENE_EINVAL 22
#define SCENE_EMFILE 24
#define SCENE_EFBIG 27
#define SCENE_ENOSPC 28
#define SCENE_ESPIPE 29
#define SCENE_EROFS 30
#define SCENE_EPIPE 32
#define SCENE_EDEADLK 35
#define SCENE_ENAMETOOLONG 36
#define SCENE_ENOSYS 38
#define SCENE_ENOTEMPTY 39
#define SCENE_EMSGSIZE 90
#define SCENE_EADDRINUSE 98
#define SCENE_ENETDOWN 100
#define SCENE_ENETUNREACH 101
#define SCENE_ECONNRESET 104
#define SCENE_ENOTCONN 107
#define SCENE_ETIMEDOUT 110
#define SCENE_ECONNREFUSED 111
#define SCENE_ECANCELED 125
#endif
