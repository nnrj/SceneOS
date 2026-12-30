# Boot contract

The token `input=usb` skips PS/2 and selects [xHCI input](usb.md) for a
graphical boot. Serial mode takes precedence.

Use `net=virtio` or `net=e1000` to select the [NIC and network service](network.md).
Both tokens, neither token or no matching device leave the guest offline.

The token `audio=hda` requests [HDA output](audio.md) on graphical and serial
boots. Startup can continue if the device is unavailable.

Use either `disk=virtio` or `disk=ahci` to select a [data controller](storage.md).
ATA is the default. When both tokens appear or the selected disk is unavailable,
mount only the boot archive.

Separately from allocatable ranges, retain up to 256 merged, half-open non-RESERVED
ranges. `scene_boot_firmware_span` requires continuous coverage by ACPI_RECLAIMABLE,
ACPI_NVS or RESERVED_MAPPED and safe HHDM addition. `scene_boot_device_span`
rejects overlaps with retained ranges. Both fail on an incomplete map.
The command-line token `pci=ports` forces [port access](pci.md).

SceneOS currently boots with Limine protocol base revision 6. The kernel
requests:

- bootloader name and version;
- optional executable command line
- HHDM offset;
- ACPI RSDP;
- memory map;
- first framebuffer
- optional [MP processor list and entries](cpu.md)
- one read-only boot filesystem module.

Ordinary boot needs a supported Limine base revision and a boot filesystem.
The adapter exposes the module as `initramfs` and `initramfs_size` for the
kernel lifetime. The framebuffer and RSDP
are optional. Without a framebuffer the default is a serial boot.
A missing or invalid RSDP prevents APIC activation and retains the 8259A
compatibility path. The physical page allocator claims `USABLE` memory-map
regions on a per-region basis.

The adapter splits the [Limine configuration](https://github.com/Limine-Bootloader/Limine/blob/trunk/CONFIG.md)
`cmdline` on spaces or tabs and recognizes the exact lowercase word `console`.
By default the desktop requires a 32-bit framebuffer at least 640×480 pixels
with three disjoint 8-bit color channels, each dimension at most 4096 and
a pitch covering the row up to 65536 bytes. Otherwise serial mode is automatic.
In serial mode the second argument to `/bin/init` is `console` or, when COM1
is unavailable, `idle`.

The token `video=virtio` requests [virtio-gpu](../development/virtio-gpu.md)
only if both the firmware framebuffer and `console` are absent. Defer input
setup until the PCI driver has a working display. A missing device or failed
configuration still selects the serial fallback.

`video=virgl` requests a separate off-screen renderer with a usable QEMU
standard VGA framebuffer. Initialization failure leaves the firmware display
active. The launcher makes the two video options exclusive. In a manual
command line `video=virtio` wins if both are present. `console` suppresses both.

Following the [Limine MP protocol](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md#mp-multiprocessor-feature),
the adapter assigns slot zero to the BSP and collects up to seven additional
xAPIC processors. Only the adapter dereferences boot tokens. It writes the
index before atomically publishing the entry with release ordering.
The kernel runs on the BSP alone without MP information or when using the PIC.
Match MP entries against enabled MADT processors by APIC ID. Skip absent or
disabled APs and compact the kernel indices. Firmware UIDs, APIC IDs and
indices remain distinct even when the tables have different orders.

The entry point is `kmain`, linked at `0xffffffff80000000`. Limine requests
occupy a distinct read-only PT_LOAD segment, while code, read-only data, and
writable data receive separate permission segments.

The boot adapter converts third-party protocol structures into SceneOS-owned
structures. No kernel code outside the adapter may depend directly on
`limine.h`, allowing protocol upgrades or additional boot paths later.
