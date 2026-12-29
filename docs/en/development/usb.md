# USB input and hotplug checks

Run `.\run.ps1 --usb` from the repository and click by screen position in
QEMU. Use `.\run.ps1 --usb mouse` for relative motion. Both disable i8042
and attach [QEMU xHCI](https://www.qemu.org/docs/master/system/devices/usb.html),
a keyboard and the chosen pointer. Only simulated devices are attached.
The image command's `--usb` sets the boot token only. Ordinary boot keeps
PS/2. See [interfaces and limits](../api/usb.md).

```powershell
python tools/scenectl.py smoke --pci --cpus 4 --lapic-scheduler --timeout 35
python tools/scenectl.py smoke --preset release --pci --pci-ports --pic --tsc-clock --timeout 35
python tools/scenectl.py smoke --desktop --usb --cpus 4 --virtio-disk --lapic-scheduler --timeout 90
python tools/scenectl.py smoke --preset release --desktop --usb mouse --pic --tsc-clock --timeout 90
python tools/scenectl.py smoke --settings --usb
python tools/scenectl.py smoke --programs --usb
```

- The PCI check attaches a full-speed keyboard behind a bridge. Each of two
  controller starts runs 33 address and disable cycles and 70 device descriptor
  reads, wrapping command, control and event rings. An invalid descriptor
  must stall. Re-address after disabling the slot. Verify DMA, paging, heap
  and MSI-X cleanup. Also check packed axes, truncated descriptors, rollover
  and repeat.
- Desktop checks cover LEDs, repeat, removal during repeat and dragging,
  and reconnection on the same ports. Continue through shell, windows,
  clicking, scrolling, layouts and Pinyin pixel checks. Both devices must
  re-enumerate. Require positive MSI-X counts with APIC and zero with PIC.
  Reject any PS/2 startup marker.
- Settings tests use 125 percent scaling with relative speed halved, click
  Save by tablet position and verify preferences after reboot. Program tests
  check coordinate bounds, legacy deltas, copy retry and invalid options.
- These checks cover QEMU. Physical low-speed devices, firmware handoff
  variations and unresponsive controllers still require separate validation.
