# Block devices and storage

## Synchronous block interface

`scene/block.h` defines device capacity, single-sector transfers and a flush
callback. Callers retain the device and kernel buffers until return. Calls
require initialized threads and IF set. `scene_block_read` and
`scene_block_write` take a starting LBA and 1 to 8 sectors of 512 bytes.
Range and wrap errors are rejected before transfer. An absent write callback
marks a read-only device. `scene_block_flush` explicitly flushes the cache.
One batch excludes BSP preemption while allowing hardware interrupts. Device
errors can leave a prefix transferred. Callers own multi-call synchronization
and recovery.

## ATA validation

`scene_ata_probe` identifies the first device on the primary legacy channel,
checking serial, LBA support, capacity and logical sector size. The driver
uses 28-bit LBA, polling PIO and cache flush. Limits per status wait are
250 ms during probe and two seconds during ordinary commands. Interrupts stay
enabled, though synchronous polling on slow hardware can delay the desktop.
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
references. Synchronous filesystem calls exclude BSP preemption, checking
user buffers page by page. Calls transfer up to 4096 bytes and report actual
counts. A bad read destination preserves the offset. Errors are negative.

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

Anonymous pipes hold 4096 bytes. Empty reads and full writes use thread wait
queues. After the last writer closes, readers drain available data then get
zero. Writes return -32 after the last reader closes. Normal and fault exits
close references immediately to allow peers to finish before reaping. Calls
can transfer short counts. Copy failures preserve buffered data. Redirection
precedes publication of the child and leaves the parent's table unchanged.

Paths allow 128 bytes including the final zero. Absolute and relative paths,
repeated slashes, dot and parent components work with root clamping.
Read-only `/bin` and `/share` are case-sensitive. The latter holds bitmap,
width and Pinyin data and two notices. Listing and reading are allowed.
Execution and writing are denied. Optional `/data` mounts a project-created
[FAT32 volume](https://elm-chan.org/docs/fat_e.html) with one 512-byte sector
per cluster, mirrored FATs and extensible directories. Short names accept ASCII
letters, digits, underscores and hyphens, stored and listed as uppercase 8.3.
Files grow across clusters. Truncation frees the old chain. Writes flush the
device cache. Following the [FAT32 directory format](https://www.cs.uni.edu/~diesburg/courses/cs3430_sp15/recitations/r07/fatspec.pdf#page=25),
subdirectories have dot and parent entries. The parent cluster is zero for
children of the root. LIST hides both entries. The limit is 65536 slots.
Every component before a slash must be a directory, including before a parent
step. MKDIR may create a directory with a trailing slash.

STAT returns a 64-bit size, 32-bit type (1 file, 2 directory with size zero)
and 32-bit flags (bit 0 read-only, bit 1 executable). FAT files cannot execute.
Deletion returns -16 while any process holds a file or uses a directory as
its working directory. This checks the disk entry or directory cluster across
aliases and inheritance. Mount points and final dot or parent components are
protected. Removal validates the chain and flushes the deletion marker before
freeing clusters. Inconsistent FAT mirrors cause an error. Long names, rename,
sparse files and power-loss recovery remain pending. A missing or unsupported disk leaves
the archive available. The kernel never auto-formats media.
