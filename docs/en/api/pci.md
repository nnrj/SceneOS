# PCI inventory and configuration reads

The BSP publishes one immutable inventory before starting APs.
See `kernel/include/scene/pci.h`. Existing drivers still use their own ports or ACPI resources.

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
