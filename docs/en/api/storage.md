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
uses 28-bit LBA, polling PIO and cache flush with a 250 ms limit per status wait.
Results distinguish absent devices, invalid requests, range, read-only, timeout
and I/O failures. See the [ATA PIO programming reference](https://wiki.osdev.org/ATA_PIO_Mode)
for ports and commands. Validation covers QEMU only. DMA, hotplug and channel
reset remain pending.

`--block` adds an independent ISA IDE controller to Q35 with an 8192-sector
disposable image. Writes require matching serial, capacity and a sector-zero
marker. Two workers write sectors 63 and 64 and the last two sectors, flush,
switch and read back. The host compares every image byte, including untouched
sectors. Ordinary boot never runs this write test.
