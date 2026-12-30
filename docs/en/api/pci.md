# PCI inventory and configuration reads

The BSP publishes one immutable inventory before starting APs.
See `kernel/include/scene/pci.h`. Block drivers can claim resources after enumeration.

| Interface | Contract |
| --- | --- |
| `scene_pci_init(boot)` | Once at boot. Returns false on unavailable configuration access, mapping or allocation failure. Releases pending pages and publishes no partial results |
| `scene_pci_count()` / `scene_pci_at(i)` | MCFG entry order, then bus, slot and function. Index from zero. Out of range returns null. Pointers remain valid for this boot |
| `scene_pci_find(class_code, subclass, interface, i)` | Exact three-byte match. Returns the zero-based match or null |
| `scene_pci_ecam(address)` | True if the address falls within an active ECAM window. Does not establish presence |
| `scene_pci_read32(f, offset, out)` | Requires an original inventory pointer and a non-null kernel output. Offsets must be aligned to four bytes, at most 4092 with ECAM or 252 with ports. Failure preserves output. Success indicates a completed read, which may return all ones |

Use from ordinary kernel work, including synchronous AP jobs. Never call from
interrupt or exception handlers. Selection, mapping and unmapping share the
memory lock. The port path saves and restores CF8 with local interrupts off.
Only use documented driver registers. Users cannot select arbitrary offsets.

`scene_pci_function` includes identity, command and status snapshots, class,
revision, raw header, INTx line and pin. Bridges include primary, secondary
and subordinate bus numbers. Decode six BARs for ordinary functions and two
for bridges. A 64-bit BAR occupies two slots, with the full address in the first
and the next slot empty. Zero can mean unassigned. The address does not
establish a safe access length. Enumeration does not measure sizes.
`msi`, `msix` and `express` hold byte offsets in the standard capability list
or zero if unavailable. Do not enable resources based on a malformed layout
(`malformed_caps` or `malformed_bars`).

## Device drivers

Use `scene/pci_driver.h` from ordinary BSP work with interrupts enabled.
Select a quiescent endpoint by vendor, device and class before taking control.
One owner per function. Serialize driver access and teardown.

| Interface | Contract |
| --- | --- |
| `scene_pci_claim(f)` | Known ordinary endpoints only. Reject bridges, invalid layouts, duplicate owners and active MSI or MSI-X. The only display allowed is [1af4:1050, class 038000](../development/virtio-gpu.md) without a console request. Require either `video=virtio` without a firmware display or `video=virgl` with the firmware framebuffer at memory-enabled `1234:1111` VGA BAR0. Never probe VGA BAR sizes. Returns a unique nonzero handle for this boot |
| `scene_pci_bar_size(h, i)` | Verified memory BAR length in bytes. Zero for invalid indices, I/O and the second half of a wide BAR |
| `scene_pci_region(h, i, offset, length)` | Map a nonempty MMIO span as kernel RW, NX, UC. Reject bounds errors, aliases and overlap with the MSI-X table or pending bits. A fully covering mapping can be reused by its owner. Partial overlap fails |
| `scene_pci_dma_allocate(h, pages, align, out)` | Supply an all-zero record. Count and power-of-two alignment are in pages. Returns zeroed contiguous storage, HHDM pointer, bus address, length and cookie |
| `scene_pci_master(h, enable)` | Requires allocated DMA pages to enable bus mastering. Initialize queues and descriptors before starting the device |
| `scene_pci_msix_attach(h, fn, context)` | With mastering off and the whole table masked, route entry zero to the BSP. Drivers can select polling on failure |
| `scene_pci_msix_detach(h)` | With mastering off, mask and restore the entry and free the vector. Keep the handler context alive until success |
| `scene_pci_msi_attach(h, fn, context)` | With mastering off, route a single MSI to the BSP. Supports 32/64-bit addresses and optional masking. Exclusive with MSI-X |
| `scene_pci_msi_detach(h)` | With mastering off, disable MSI, restore and verify address, data, control and optional mask, then release the vector |
| `scene_pci_dma_free(h, buffer)` | After reset and master disable, submit the original record. Clears both data and record and rejects stale cookies, double and cross-device release |
| `scene_pci_release(h)` | Stop access, detach interrupts, free all DMA and disable mastering first. Unmaps all MMIO, reclaims storage, restores command and invalidates the handle |

Only firmware-assigned memory resources are supported. Measure masks with
decoding off, restore and verify the BARs. Halfword command writes preserve
status. Exclude known ranges, other assigned starts and complete claimed
ranges. The firmware must assign non-overlapping resources because unclaimed
BAR lengths are unknown. No reassignment or IOMMU. Q35 DMA uses coherent
physical addresses and assumes trusted devices. See
[PCI driver lifecycle](https://docs.kernel.org/PCI/pci.html) and
[block storage](storage.md).

## User space

`int pci_info(size_t index, struct scene_pci_info *info)` uses call 42,
`PCI_INFO`. Pass index, output, size 16 and three zeros. Returns 1 on success,
0 past the end without touching output, `-SCENE_EINVAL` on bad size or
reserved arguments and `-SCENE_EFAULT` on a match with unwritable output.

The little-endian record contains three 16-bit words (segment, vendor, device)
and ten bytes (bus, slot, function, class, subclass, programming interface,
revision, header, flags, interrupt pin). Flag bits 0–3 indicate MSI, MSI-X,
PCI Express and malformed layout. This gives no physical addresses, arbitrary
configuration reads, writes or interrupt privileges.
See [acceptance and limits](../development/pci.md).
