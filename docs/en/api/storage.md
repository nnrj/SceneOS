# Block devices and storage

## Synchronous block interface

`scene/block.h` defines device capacity, single-sector transfers and a flush
callback. Callers retain the device and kernel buffers until return. Calls
require initialized threads and IF set. `scene_block_read` and
`scene_block_write` take a starting LBA and 1 to 8 sectors of 512 bytes.
Range and wrap errors are rejected before transfer. An absent write callback
marks a read-only device. `scene_block_flush` explicitly flushes the cache.
Requests cannot interleave within one batch. Device
errors can leave a prefix transferred. Callers own multi-call synchronization
and recovery.

### Controller ownership

Only BSP bootstrap may probe, transfer directly and close while the service
is inactive. After mount and preemption start, bootstrap calls
`scene_block_start(&device)` and retains the original record. Only waitable
BSP/AP workers may now submit for this device. Reject bootstrap, interrupt
context, preemption guards, recursive submissions and copies of the record.
A high-priority BSP worker processes whole batches and flushes in FIFO order,
yielding while waiting for the device. Requests and completion queues live
on the caller's stack. A cancelled wait retries until completion or failure.
`scene_block_active()` checks the service and `scene_block_attached(&device)`
checks record identity. Bootstrap calls `scene_block_stop(&device)` to stop
and reap the worker. Stop fails while submissions are outstanding.

## SATA AHCI

`disk=ahci` selects a dedicated Q35 data controller. In `scene/ahci.h`,
`scene_ahci_probe(serial, out)` and `scene_ahci_close(&device)` require BSP
bootstrap and a stopped queue. Close accepts only the original binding record
and invalidates it on success. `scene_ahci_interrupts()` reports the MSI count.

Only ICH9 8086:2922 at `0000:00:06.0`, class 01:06:01, is eligible. Require
a link on port 0, empty remaining ports, no pending commands and no firmware
handoff requirement. Skip the onboard boot controller. IDENTIFY checks a nonempty
space-padded 20-byte serial, DMA, LBA48, logical sector size of 512 bytes,
capacity and FLUSH CACHE EXT. VFS mounts only `SCENEOS-DATA-0001`.

Check BAR5 bounds. The command list, received FIS, command table and a single
PRD with a bounce buffer fit on one private DMA page. Slot zero serializes
READ DMA EXT, WRITE DMA EXT and FLUSH CACHE EXT. MSI wakes the worker, with
periodic rechecks for missed notifications and polling when MSI is unavailable.
Copy reads out only after CI clears with valid port, link, task file and byte
count. Commands time out after two seconds. Fail the request, stop command
and FIS engines, reset and confirm disk identity and capacity before accepting
later requests. Never replay failed writes automatically. Retain DMA unless
shutdown is confirmed. NCQ, port multipliers and hotplug remain open. See
[checks and specifications](../development/pci.md).

## Modern virtio-blk

`scene/virtio_block.h` supports `disk=virtio`. Bind one `1af4:1042` endpoint
at a time. Probe multiple candidates with GET_ID and require an exact,
nonempty, zero-padded serial of at most 20 bytes.
`scene_virtio_block_probe(serial, out)` initializes a synchronous block
device on BSP bootstrap. Retain the original record. Stop all users
before `scene_virtio_block_close(&device)` resets and unbinds the device.
Read-only media omit write and flush callbacks. Writable media require FLUSH.
VFS mounts only a matching disk with both callbacks.

The driver follows sections 2.7, 3.1, 4.1 and 5.2 of
[VIRTIO 1.2](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html).
Use modern PCI capabilities, VERSION_1 and split queues. Reject ACCESS_PLATFORM
because platform DMA mappings are unavailable. One outstanding request shares
a dedicated DMA page with up to 32 descriptors, available and used rings,
a 16-byte header, a 512-byte bounce buffer and a status byte. Memory barriers
order publication and consumption. Check the configuration generation around
capacity reads and validate completion ID, size, status and generation.
Only successful reads reach caller buffers. The worker limits MSI-X waits
to 20 ms per iteration to recover from lost notifications.

MSI-X or timer interrupts wake the waiter. The used index indicates completion.
Without MSI-X, poll and read ISR. Limit each request to two seconds and reset
to one second. An ordinary device I/O error preserves the queue. Timeouts,
invalid completions and configuration changes stop transfers and trigger reset.
Keep DMA memory pinned on unconfirmed reset. Multi-queue support, online
resizing and hotplug are pending. See [PCI resources](pci.md) and
[disposable disk checks](../development/pci.md).

## ATA validation

`scene_ata_probe` identifies the first device on the primary legacy channel,
checking serial, LBA support, capacity and logical sector size. The driver
uses 28-bit LBA, polling PIO and cache flush. Limits per status wait are
250 ms during probe and two seconds during ordinary commands. Interrupts stay
enabled. After 200 µs of polling, the worker sleeps with a 1 ms target between checks.
Results distinguish absent devices, invalid requests, range, read-only, timeout
and I/O failures. See the [ATA PIO programming reference](https://wiki.osdev.org/ATA_PIO_Mode)
for ports and commands. Validation covers QEMU only. DMA, hotplug and channel
reset remain pending.

`--block` adds an independent ISA IDE controller to Q35 with an 8192-sector
disposable image. Writes require matching serial, capacity and a sector-zero
marker. Two workers write sectors 63 and 64 and the last two sectors, flush,
switch and read back. The host compares every image byte, including untouched
sectors. Ordinary boot never runs this write test. `--block --slow-disk` uses
[QEMU throttling](https://www.qemu.org/docs/master/system/invocation.html) to limit the disposable disk to two write requests
per second. The transfer must take at least 500 ms and every byte must match.

## Descriptors and paths

Each process has 16 slots. Descriptors 0 to 2 initially target the console.
Children inherit the working directory and descriptors. Inherited and duplicated
entries share offsets. Close drops one reference. Exit releases outstanding
references. FAT32 reads, writes and seeks may execute on the calling CPU.
FIFO handoff grants exclusive ownership of a volume across path checks, shared
offset changes, journaling, flush and commit. Release the wait lock before
user copies and device waits. A slow operation can still delay other users
of the same volume. Check user buffers page by page. Calls transfer up to 4096 bytes and report actual
counts. A bad read destination preserves the offset. Errors are negative.

Direct console reads in desktop mode return `-EAGAIN`. The graphical terminal
uses pipes. In serial mode reads from inherited or duplicated console input
block for a line. A zero-length read returns zero immediately. The call
queues for exclusive reader access with scheduling enabled.
Bad destinations return `-EFAULT` and preserve unread data. Cancelled waits
return `-ECANCELED`. Console endpoints do not support SEEK or pipe POLL.

After [irrecoverable display loss](desktop.md), only the original `init`
directly spawning the archive `/bin/sh` without redirection can switch to a
fresh serial input. The shell and its children inherit the new endpoint.
Old processes and their copies of the old input still get `-EAGAIN`.
If COM1 is unavailable the system goes idle.

[COM1](https://wiki.osdev.org/Serial_Ports) runs at 115200 8N1. IRQ4 on the
BSP takes up to 256 bytes at a time and wakes a thread for editing and echo.
The ring holds 8192 bytes. Lines hold up to 4095 bytes plus LF. CR, LF and
CRLF each end one line. Ctrl+D on an empty line returns EOF once.
Receive overflow flushes the queue and requires a fresh line boundary.
Input loss, overlong lines, invalid UTF-8 and unsupported controls discard the
whole line with `-EIO`. Signals, cursor movement and wide-glyph erase
correction remain unavailable.

| Number | Interface | Contract |
| --- | --- | --- |
| 10 | WRITE(fd, buffer, size) | Write a file or console |
| 12 | OPEN(path, flags) | Lowest available descriptor, read, write, read/write, create, truncate, append |
| 13 | READ(fd, buffer, size) | Zero at EOF |
| 14 | CLOSE(fd) | Zero on success |
| 15 | SEEK(fd, delta, origin) | From start, current or end, bounded by file size |
| 16 | LIST(path, index, name) | 128-byte output buffer, 1 for an entry, 0 for end |
| 17 | CHDIR(path) | Change this process's working directory |
| 18 | GETCWD(buffer, size) | Length excluding the final zero |
| 19 | DUP2(old, new) | Replace destination, share open file, return destination |
| 20 | PIPE(ends) | Store two 32-bit descriptors, read end followed by write end |
| 21 | SPAWN_IO(argc, argv, in, out) | Keep only selected input, output and inherited error in the child |
| 22 | POLL(fd) | Query READ, WRITE and HUP bits on one pipe endpoint |
| 30 | MKDIR(path) | Create one directory under an existing parent, -17 for duplicates |
| 31 | UNLINK(path) | Remove a regular file, -21 for a directory |
| 32 | RMDIR(path) | Remove an empty directory, -39 if nonempty, -20 for a file |
| 33 | STAT(path, info) | Fill a 16-byte `struct scene_stat`, zero on success |
| 34 | RENAME(old, new) | Rename or move a file or directory on the same data volume without replacement |
| 35 | PUBLISH(fd, new) | Move a private staging file by descriptor or discard it with a null target. Success closes the descriptor |
| 36 | LIST_EX(path, index, name, capacity) | UTF-8 name including terminator. Return -36 for insufficient space, 1 for an entry, 0 for end |
| 39 | FS_REVISION() | Current mount revision, zero with the archive alone |
| 40 | FS_GUARDED(revision, operation, path, argument) | Compare the revision and perform one path operation in the same VFS critical section |
| 41 | DIR_INDEX(path, revision) | Return the LIST_EX index within the parent if the revision matches |
| 52 | DIR_REVISION(path) | Observe one directory for read validation |

`dir_revision(path)` takes the path and five zeros. Root and archive return zero.
A FAT32 directory returns a mount-local positive value shared by long names and
aliases. Compare on the same path and watch its parent to detect replacement.
Creating, removing, moving, publishing, truncating or rewriting a direct child,
including same-size writes, invalidates the value. Ordinary writes deeper down
affect only their immediate parent. Moving a directory invalidates all observations.
The cache holds 128 directories and eviction produces a fresh value.
For writes keep using volume-wide FS_GUARDED. Non-directories return -20,
missing paths -2, bad arguments -22, bad addresses -14, failed volumes or
exhausted counters -5.

The read-only boot archive holds up to 512 files and 256 implicit directories,
excluding the root. Siblings receive zero-based indices in first appearance
order. Exceeding either limit fails the mount and leaves no partial index.
See [shared limits](../../../include/scene/newc.h) for path and manifest sizes.

Read-only archive reads and seeks run on any scheduling CPU. An open file
reserves its offset for one read or seek across inherited and duplicated
descriptors. A single-threaded caller owns its reference throughout the call.
Descriptor installation, closing, duplication and directory changes use the BSP.

Pipe reads, writes and POLL also run on the current CPU. One reader can
reserve the head while a writer reserves the tail. The condition lock covers
reservation, commit and notification. Copies happen outside it. POLL reports
READ or WRITE only when the direction is available. HUP can accompany READ
when buffered data remains after the last writer closes.

Anonymous pipes hold 4096 bytes. Empty reads and full writes use thread wait
queues. After the last writer closes, readers drain available data then get
zero. Writes return -32 after the last reader closes. Normal and fault exits
close references immediately to allow peers to finish before reaping. Calls
can transfer short counts. Copy failures preserve buffered data. Redirection
precedes publication of the child and leaves the parent's table unchanged.

Paths allow 1024 bytes including the final zero and up to 128 levels. Absolute and relative paths,
repeated slashes, dot and parent components work with root clamping.
Read-only `/bin` and `/share` are case-sensitive. The archive builds a tree
of components with directories ordered by first descendant. LIST and LIST_EX
enumerate immediate children only. DIR_INDEX follows that same order. A directory
is read-only, reports size zero and supports CHDIR. A file used as an intermediate
component returns -20. `/share` holds fonts, input data, notices, libraries and
the SDK. Reads are allowed. Direct execution and writing are denied. Optional `/data` mounts a project-created
[FAT32 volume](https://elm-chan.org/docs/fat_e.html) with one 512-byte sector
per cluster, mirrored FATs and extensible directories. Short names accept ASCII
letters, digits, underscores, tildes and hyphens, stored and listed as uppercase 8.3.
Files grow across clusters. Truncation frees the old chain. Writes flush the
device cache.

Open validates the full chain against both FATs. Each walk keeps one pair
of FAT sectors, compares each link separately and drops the pair after an
allocation. Each open file remembers the last transferred cluster, its logical
index and volume revision. Write hints become visible only after commit. A
forward transfer can resume there and checks every intervening link. Seeking
to an earlier cluster, another commit or revision exhaustion forces a walk
from the head. Descriptors sharing the offset share this hint. File contents,
on-disk layout and flush ordering are unchanged.

Following the [FAT32 directory format](https://www.cs.uni.edu/~diesburg/courses/cs3430_sp15/recitations/r07/fatspec.pdf#page=25),
subdirectories have dot and parent entries. The parent cluster is zero for
children of the root. LIST hides both entries. The limit is 65536 slots.
Every component before a slash must be a directory, including before a parent
step. MKDIR may create a directory with a trailing slash.

STAT returns a 64-bit size, 32-bit type (1 file, 2 directory with size zero)
and 32-bit flags (bit 0 read-only, bit 1 executable). FAT files cannot execute.

## Long names

Other valid names in `/data` keep their spelling in [VFAT records](https://elm-chan.org/docs/fat_e.html).
A component can use 255 UTF-16 units. Each record holds 13 units in a descending
sequence across potentially fragmented directory clusters. Embedded spaces are
allowed. Control characters, the symbols `" * / : < > ? \\ |`, trailing dots or
spaces, U+FFFE, U+FFFF and malformed UTF-8 are rejected. Scanning a bad sequence,
checksum, surrogate pair, padding or orphan prefix returns -5.

Long names share a namespace with 8.3 aliases. Generated aliases have a tilde
and a unique numeric suffix. Comparisons use the C and S mappings in
[Unicode 16.0 simple case folding](https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt)
without locale-specific rules or normalization. Both paths share open-file
protection. RENAME of the same entry preserves spelling even for case-only changes.

Pass 766 bytes to `listdir_ex` to hold up to 765 UTF-8 bytes and the final zero.
Insufficient capacity leaves the user buffer untouched. Legacy `listdir` keeps
its 128-byte bound and falls back to the short alias if needed. The full path
still has to fit the byte and depth limits.

## Revision and conditional operations

Call `fs_revision()` before and after listing. Use a listing only if both values
match and are nonnegative. Every successful nonempty FAT transaction increments
the revision, including in-place updates and cluster reclamation. The value
expires on remount. A failed volume or counter exhaustion returns -5. Writes
anywhere on the volume can invalidate a selection.

`fs_guarded(revision, operation, path, argument)` accepts OPEN with flags,
RENAME with the destination pointer, and CHDIR, MKDIR, UNLINK or RMDIR with
zero as the last argument. A stale revision returns -11 before lookup.
An unsupported operation returns -22. Matching revisions use the original
permissions, validation, busy checks and results. Refresh and reselect after
a conflict. Never retry deletion automatically on the new path. Relative
paths require a fresh listing after changing working directory too. No lock
or snapshot spans calls.

Use `dir_index(path, revision)` to locate a renamed entry. The zero-based
index skips deleted records and dot entries, counting a long name and alias
once. Root has no parent index and returns -22. A stale version returns -11.
FAT counts entries during lookup. Recheck the revision when reading the page.

Pass `SCENE_O_STABLE` (128) alone to OPEN for a read handle that excludes
writers. Existing writers block this open with -16. Reads may continue,
but opening for write or truncation returns -16 until the final stable
reference closes, including DUP2 and inherited handles. Aliases have the
same protection. Files uses this mode for previews and copies.

## Moving and publishing files

Removal and moves return -16 for open files, working directories and their
ancestors. The kernel checks disk entries and directory clusters across all
processes, aliases and inherited references. Mount points and final dot or
parent components are protected. RENAME takes the full new path. It succeeds
for the same entry and returns -17 for other existing targets. Moving a subtree
updates its parent entry and rejects a target within that subtree with -22.

OPEN accepts `SCENE_O_EXCL` (32) with create and write access. A collision
returns -17 before any truncation. `SCENE_O_PRIVATE` (64) requires exclusive
creation and blocks other opens while referenced. PUBLISH accepts only a private
descriptor with exactly one reference. Failure retains it for retry or discard.
Ordinary close or process exit releases the exclusion and leaves a visible file
for cleanup.

`SCENE_O_TRACK_REVISION` (256) accepts PRIVATE exclusive creation or exactly
RDWR for an existing regular file. The latter cannot create, truncate or publish
and provides no read stability. The kernel records the mount revision at open and checks it before nonempty writes and
publication by path. Successful writes update the descriptor revision in the
same VFS critical section. DUP2 and inheritance share that state. Any other
commit makes subsequent writes and named publication return -11. Revision
exhaustion returns -5. `publish(fd, 0)` can still discard the original file by
handle. Do not retry using an unguarded path after a conflict.

[`mkinit`](../development/user-programs.md) uses one volume revision for stable
reads of the list, boot inputs and replacement files. It builds the archive
in an anonymous mapping, then uses the initial revision to exclusively create
a tracked private file. It publishes only after writing all bytes. On conflict,
it discards staging by handle and leaves existing destinations intact.

Files and `cp` open the STABLE source and tracked staging file at the same
initial revision per copy. Each WRITE commits separately. The working directory
stays fixed through publication at EOF. Multiple sources are independent.

## Data volume recovery

Mounting requires the project 64 MiB format, device serial, matching volume ID,
geometry and backup boot sector. Reserved sector 8 holds a little-endian
`SCNJNL01` header and sectors 9 through 31 hold up to 23 original sectors.
Older volumes require an all-zero journal area, initialized on first write.
Unsupported disks leave the boot archive available. The kernel never formats
media. Back up old images first and avoid writing a pending log with older kernels.

1. Merge changes by sector in heap memory. Write and flush the original sectors,
   then write and flush the header with target LBAs and CRC32 checksums.
2. Write and flush directories, file data and both FATs. Clear the active
   record and flush. Large writes can return short counts. Removal and truncation
   validate the whole chain. Large releases persist a next cluster and remaining
   count at each batch commit.
3. A failed home write triggers rollback. Failed rollback or uncertain final
   commit disables further I/O on that mount and returns -5. Remount validates
   the header, every image, address bounds and uniqueness before replay, then
   resumes any outstanding release. Replay can itself be interrupted. If the
   final flush failed, check the actual outcome after remount.

Validation assumes ordered flushes and sector writes in QEMU. Torn headers or
damaged undo images fail closed. Physical power loss, devices ignoring flushes
and arbitrary media damage remain unverified. Sparse files remain pending.
