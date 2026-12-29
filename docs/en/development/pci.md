# Firmware tables and PCI

Run `lspci` in Terminal or the serial shell. In
`0000:00:1f.2 8086:2922 010601 SATA AHCI`, the numeric columns show
segment and bus/device/function, vendor and device IDs, and class, subclass
and programming interface. Addresses reflect this boot's firmware assignments.

## Discovery

1. The boot adapter retains HHDM ranges under the
   [Limine protocol](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md).
   ACPI checks the entire readable span before validating each of the RSDP,
   root and target tables. Limits are 4 KiB for RSDP and 1 MiB per SDT.
   See [ACPI chapter 5](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html)
   for lengths and checksums.
2. `arch/x86_64/pci.c` checks MCFG revision 1, entry lengths, reserved fields,
   physical address width, 1 MiB alignment, bus ranges, same-segment overlap
   and physical aliasing. Limit 32 windows. The [MCFG base](https://docs.kernel.org/PCI/acpi-info.html)
   always refers to bus zero. Add the absolute bus shifted by 20, slot by 15
   and function by 12 to get the physical page. Temporarily map at
   `0xffffe00000003000` as supervisor, read-only, NX and UC.
3. Missing or unusable tables and `pci=ports` select a probe for mechanism 1
   on segment 0 via CF8/CFC. Both paths share the
   [configuration decoder](https://wiki.osdev.org/PCI) and inventory builder.
   Scan 32 slots per bus and functions 1–7 only when function 0 indicates
   multifunction. Scanning windows covers multiple roots without following
   malformed bridge cycles.
4. Each physical page holds 28 records. Publish only after a complete scan.
   Discovery preserves command bits, BARs, interrupt settings and bus numbers.
   See [API](../api/pci.md).

## Acceptance

```powershell
python tools/scenectl.py smoke --pci --cpus 4 --lapic-scheduler --timeout 35
python tools/scenectl.py smoke --preset release --pci --pci-ports --pic --tsc-clock --timeout 35
python tools/scenectl.py smoke --shell --timeout 45
python tools/scenectl.py smoke --console
```

`--pci` uses private QMP pipes and waits for the desktop and idle wakeup.
Add two PCIe bridges in one slot, downstream xHCI and virtio functions,
a 64-bit BAR and three full eight-function slots. Compare the exact address
set, IDs, class and subclass, bridge bus numbers, decoded nonzero BAR
addresses, types and prefetch bits to
[QEMU query-pci](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-QMP-query-pci).
Require a second inventory page and an address above 4 GiB. Kernel checks
cover table bounds, checksums, gaps, overlapping windows, invalid capability
chains, device page permissions, parallel reads on every CPU and unchanged
frame and table counts. Ordinary builds omit the kernel tests.
`--shell` checks the ABI and a pipeline. `--console` checks ordinary command output.

## Resource and driver acceptance

In addition to discovery, `--pci` uses a dedicated test endpoint for
exclusive claims, BAR sizing, bounds and mapping reuse, contiguous DMA,
stale cookies and register and memory restoration. Check protection of the
MSI-X table on downstream xHCI. With APIC, verify vector ownership, duplicate
rejection and restoration. A full-speed keyboard behind the bridge exercises [xHCI wraps and reset](usb.md).

```powershell
.\run.ps1 --virtio-disk
python tools/scenectl.py smoke --block --virtio-disk --slow-disk --cpus 2 --timeout 30
python tools/scenectl.py smoke --preset release --block --virtio-disk --pci-ports --pic --tsc-clock --timeout 20
python tools/scenectl.py smoke --files --virtio-disk --cpus 8 --lapic-scheduler --timeout 45
python tools/scenectl.py smoke --preset release --file-manager --virtio-disk
```

ATA remains the default. Explicit `--virtio-disk` attaches the same project
disk via modern-only virtio-blk and supplies `disk=virtio` to Limine.
The image command accepts the same flag. Directory boot uses an ephemeral
snapshot of the matching firmware variable template to avoid OVMF creating
NvVars on FAT. QEMU pairs its x86-64 image with
[edk2-i386-vars.fd](https://github.com/qemu/qemu/blob/master/pc-bios/descriptors/60-edk2-x86_64.json).
Test with copies. Never have two guests write the same disk at once.

`--block --virtio-disk` recreates only `block-test.raw` and
`block-readonly.raw` as test disks in the build directory.
Inject EIO on sector 71 of the read-only probe using
[blkdebug](https://www.qemu.org/docs/master/devel/testing/blkdebug.html).
Verify failure, preservation of caller bytes, a successful adjacent read,
write protection, teardown, serial selection and resource reclamation.
Two workers exercise the writable disk. Check its signature, bounds, flush,
ring reuse, interrupt count and every byte of the image. Each online CPU must
submit a read. With `--slow-disk`, other threads must run during a pending
write and cancellation must retain the buffer. A separate ordering check
covers whole batches, flush, partial failure and subsequent requests.
`--files` injects a
journal interruption across two boots and the host independently verifies
files, cluster chains and both FAT copies. Files exercises the same VFS
through the desktop. See [storage](../api/storage.md).

IOMMU support, hotplug, PCIe extended capabilities, ACPI AML and physical
hardware validation remain open.

## Dedicated SATA data disk

```powershell
.\run.ps1 --ahci-disk
python tools/scenectl.py smoke --block --ahci-disk --slow-disk --cpus 4 --lapic-scheduler --timeout 30
python tools/scenectl.py smoke --preset release --block --ahci-disk --pic --pci-ports --tsc-clock --timeout 25
python tools/scenectl.py smoke --preset release --files --ahci-disk --cpus 8 --lapic-scheduler --timeout 45
python tools/scenectl.py smoke --file-manager --ahci-disk --usb
```

`--ahci-disk` passes `disk=ahci` for port zero of a separate ICH9 controller
at `0000:00:06.0` on Q35. The boot adapter at `00:1f.2` stays untouched.
Choose either this flag or `--virtio-disk`. All three controllers share the
same project data disk for `run`. Avoid concurrent mounts. Smoke uses
separate disposable media.

Require heap, page table and physical page counts to return to baseline
after a mismatched serial. Inject a read failure at sector 71 and a one-shot
write failure at 72. Both must report failure, reset and identify the same
disk again. Preserve the caller's read buffer and never replay the write.
Follow with worker transfers and flush. Verify MSI counts, polling fallback,
cancellation and teardown. Compare every byte of the image on the host.
Check journal recovery across reboots and use Files through the same FAT32
and block queue paths.

[AHCI 1.3.1](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/serial-ata-ahci-spec-rev1-3-1.pdf) ·
[ATA commands](https://github.com/torvalds/linux/blob/master/include/linux/ata.h) ·
[QEMU ICH9](https://github.com/qemu/qemu/blob/master/hw/ide/ich.c) ·
[QEMU AHCI](https://github.com/qemu/qemu/blob/master/hw/ide/ahci.c) ·
[QEMU IDENTIFY](https://github.com/qemu/qemu/blob/master/hw/ide/core.c)
