#include <scene/abi.h>
#include <scene/address_space.h>
#include <scene/audio.h>
#include <scene/nic.h>
#include <scene/entropy.h>
#include <scene/pci.h>
#include <scene/physical.h>
#include <scene/clock.h>
#include <scene/display.h>
#include <scene/process.h>
#include <scene/program.h>
#include <scene/thread.h>
#include <scene/vfs.h>

#include "process_internal.h"
#include "request_internal.h"
#include "thread_internal.h"
#include "ipc_internal.h"

/* Only services synchronized for AP execution may stay on the caller's CPU. */
bool scene_syscall_local(uint64_t number, uint64_t first) {
    switch (number) {
        case SCENE_SYS_ABI:
        case SCENE_SYS_GETPID:
        case SCENE_SYS_GETPPID:
        case SCENE_SYS_YIELD:
        case SCENE_SYS_SLEEP_UNTIL:
        case SCENE_SYS_SEND:
        case SCENE_SYS_RECEIVE:
        case SCENE_SYS_ALLOW_SENDER:
        case SCENE_SYS_SERVICE:
        case SCENE_SYS_REQUEST:
        case SCENE_SYS_PCI_INFO:
            return true;
        case SCENE_SYS_READ:
        case SCENE_SYS_WRITE:
        case SCENE_SYS_SEEK:
        case SCENE_SYS_POLL:
            return scene_vfs_local(number, first);
        default:
            return false;
    }
}

int64_t scene_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c,
    uint64_t d, uint64_t e, uint64_t f) {
    switch (number) {
        case SCENE_SYS_ABI: {
            if (c || d || e || f || (a && b < sizeof(struct scene_abi_info)) || (!a && b)) {
                return -SCENE_EINVAL;
            }
            if (!a) {
                return sizeof(struct scene_abi_info);
            }
            _Static_assert(SCENE_ABI_LAST_CALL < 63, "Extend the discovery bitmap");
            const struct scene_abi_info info = {
                .major = SCENE_ABI_MAJOR, .minor = SCENE_ABI_MINOR,
                .machine = SCENE_ABI_MACHINE, .bytes = sizeof(struct scene_abi_info),
                .page_size = SCENE_PAGE_SIZE,
                .calls = {(UINT64_C(2) << SCENE_ABI_LAST_CALL) - 2U, 0}
            };
            return scene_space_write(scene_space_current(), a, &info, sizeof(info))
                ? (int64_t)sizeof(info) : -SCENE_EFAULT;
        }
        case SCENE_SYS_LINK:
            return (d | e | f) ? -SCENE_EINVAL : scene_process_link(a, b, c);
        case SCENE_SYS_RANDOM:
            return (c | d | e | f) ? -SCENE_EINVAL : scene_entropy_read(a, b);
        case SCENE_SYS_SERVICE:
            return (b | c | d | e | f) ? -SCENE_EINVAL : scene_service_lookup(a);
        case SCENE_SYS_NIC:
            return (d | e | f) ? -SCENE_EINVAL : scene_nic_call(a, b, c);
        case SCENE_SYS_REQUEST:
            return (e | f) ? -SCENE_EINVAL : scene_request_call(a, b, c, d);
        case SCENE_SYS_AUDIO:
            return (d | e | f) ? -SCENE_EINVAL : scene_audio_call(a, b, c);
        case SCENE_SYS_AFFINITY:
            return !(b | c | d | e | f) && scene_thread_user_set_affinity(a) ? 0 : -SCENE_EINVAL;
        case SCENE_SYS_PCI_INFO: {
            if (c != sizeof(struct scene_pci_info) || d || e || f) {
                return -SCENE_EINVAL;
            }
            const struct scene_pci_function *entry = scene_pci_at(a);
            if (!entry) {
                return 0;
            }
            const struct scene_pci_info info = {
                .segment = entry->address.segment, .vendor = entry->vendor, .device = entry->device,
                .bus = entry->address.bus, .slot = entry->address.slot,
                .function = entry->address.function, .class_code = entry->class_code,
                .subclass = entry->subclass, .interface = entry->interface, .revision = entry->revision,
                .header = entry->header, .interrupt_pin = entry->interrupt_pin,
                .flags = (entry->msi ? SCENE_PCI_HAS_MSI : 0U) |
                    (entry->msix ? SCENE_PCI_HAS_MSIX : 0U) |
                    (entry->express ? SCENE_PCI_EXPRESS : 0U) |
                    (entry->malformed_caps || entry->malformed_bars ? SCENE_PCI_BAD_LAYOUT : 0U)
            };
            return scene_space_write(scene_space_current(), b, &info, sizeof(info)) ? 1 : -SCENE_EFAULT;
        }
        case SCENE_SYS_EXIT:
            scene_process_exit((int32_t)a);
        case SCENE_SYS_GETPID:
            return (int64_t)scene_process_current();
        case SCENE_SYS_YIELD:
            return scene_thread_yield() ? 0 : -1;
        case SCENE_SYS_CLOCK_NS:
            return (int64_t)scene_clock_monotonic_ns();
        case SCENE_SYS_MAP_ANON:
        case SCENE_SYS_UNMAP:
            return (b | c | d | e | f) != 0 ? -SCENE_EINVAL : scene_process_memory(number, a);
        case SCENE_SYS_SLEEP_UNTIL: {
            const enum scene_wait_result result = scene_thread_sleep_until(a);
            return result == SCENE_WAIT_SATISFIED ? 0 :
                result == SCENE_WAIT_CANCELLED ? -SCENE_ECANCELED : -SCENE_EINVAL;
        }
        case SCENE_SYS_SEND:
            return scene_ipc_send(a, b, c, d);
        case SCENE_SYS_RECEIVE:
            return scene_ipc_receive(a, b);
        case SCENE_SYS_ALLOW_SENDER:
            return scene_ipc_allow(a, b);
        case SCENE_SYS_SPAWN:
            return scene_program_spawn_user(a, b, false, 0, 0);
        case SCENE_SYS_SPAWN_IO:
            return scene_program_spawn_user(a, b, true, c, d);
        case SCENE_SYS_WAIT:
        case SCENE_SYS_TRY_WAIT:
            return scene_process_wait_user(a, b, number == SCENE_SYS_WAIT);
        case SCENE_SYS_COMPOSE:
        case SCENE_SYS_PROJECT:
            return (e | f) ? -SCENE_EINVAL : scene_display_compose(a, b, c, d,
                number == SCENE_SYS_PROJECT);
        case SCENE_SYS_PRESENT_SCALED:
            return (d | e | f) ? -SCENE_EINVAL : scene_display_call(number, a, b, c);
        case SCENE_SYS_DISPLAY:
        case SCENE_SYS_PRESENT:
        case SCENE_SYS_INPUT:
        case SCENE_SYS_INPUT_RAW:
        case SCENE_SYS_WINDOW_PARENT:
            return scene_display_call(number, a, b, c);
        case SCENE_SYS_DIR_REVISION:
            return (b | c | d | e | f) ? -SCENE_EINVAL : scene_vfs_call(number, a, 0, 0, 0);
        case SCENE_SYS_WRITE:
        case SCENE_SYS_OPEN:
        case SCENE_SYS_READ:
        case SCENE_SYS_CLOSE:
        case SCENE_SYS_SEEK:
        case SCENE_SYS_LIST:
        case SCENE_SYS_LIST_EX:
        case SCENE_SYS_FS_REVISION:
        case SCENE_SYS_FS_GUARDED:
        case SCENE_SYS_DIR_INDEX:
        case SCENE_SYS_CHDIR:
        case SCENE_SYS_GETCWD:
        case SCENE_SYS_MKDIR:
        case SCENE_SYS_UNLINK:
        case SCENE_SYS_RMDIR:
        case SCENE_SYS_STAT:
        case SCENE_SYS_RENAME:
        case SCENE_SYS_PUBLISH:
        case SCENE_SYS_DUP2:
        case SCENE_SYS_PIPE:
        case SCENE_SYS_POLL:
            return scene_vfs_call(number, a, b, c, d);
        case SCENE_SYS_GETPPID:
            return (int64_t)scene_process_parent();
        default:
            return -SCENE_ENOSYS;
    }
}
