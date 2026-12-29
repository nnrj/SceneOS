# USB xHCI and HID

`input=usb` selects xHCI and skips PS/2 on graphical boots. The default path
leaves USB controllers alone. See the [boot contract](boot-contract.md) and
[validation instructions](../development/usb.md).

## Controller

BSP bootstrap calls `scene_usb_start()` after enabling preemption. Success
starts the first PCI `0c:03:30` controller and its service worker. Devices
enumerate independently. Require firmware to have released ownership.
[PCI services](pci.md) claim BAR0, allocate coherent DMA memory and try MSI-X
entry zero. The handler acknowledges and wakes a single BSP worker. That
worker checks event cycle, completion code, slot, endpoint and TRB pointer.
Polling targets 1 ms without MSI-X. Interrupt waits recheck within 10 ms
subject to scheduler resolution. Commands and control transfers time out
after one second.

See chapters 4, 5 and 6 of [xHCI 1.2b](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf).
Use 4 KiB pages, up to 64 root ports, 8 slots and 32 scratchpad pages.
Support 32 or 64 byte contexts. Each 64-entry command or transfer ring ends
with a link that toggles the cycle. The event ring holds 128 entries. Allow
one outstanding transfer per endpoint. Retain DMA on unconfirmed reset.
After failure, bootstrap calls `scene_usb_collect()` to reap an exited worker.

## Devices and input

Identify USB 2 root ports by Supported Protocol capabilities. Debounce for
100 ms before reset and addressing. Read device, first configuration,
interface, HID and endpoint descriptors. Accept one interface, alternate
setting zero, one interrupt IN endpoint, packets up to 64 bytes and descriptors
up to 1024 bytes. On removal, emit releases for held keys and buttons.
Wait for Disable Slot completion before reusing contexts. Retry failed
endpoints at most twice.

Support one boot keyboard and one pointer at a time. Keyboard protocol and
LED handling follow appendices B and F of [HID 1.11](https://www.usb.org/sites/default/files/hid1_11.pdf).
Compare modifiers and six key slots as sets, ignoring reordered keys,
duplicates and error reports. Repeat eligible keys after 500 ms at roughly
33 ms intervals. Layout belongs to the desktop. Pointers use report protocol.
Parse buttons, X, Y, vertical wheel, constant padding and logical ranges in
an unnumbered Generic Desktop Mouse application. Fields span 1 to 16 bits.
Normalize absolute positions to 0 through 65535. See [input](input-events.md)
and [desktop delivery](desktop.md). External hubs, SuperSpeed ports, composite
devices, numbered reports, controller hotplug and IOMMU support remain open.
