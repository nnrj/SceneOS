# virtio-gpu 2D display

Ordinary boot uses the firmware framebuffer. Start QEMU with
`.\run.ps1 --virtio-gpu`, optionally adding `--usb --cpus 4 --virtio-disk`.
In Terminal, run `lspci` and look for
`0000:00:08.0 1af4:1050 038000 virtio-gpu`. Try `echo hello | upper`,
move the pointer, drag a window and click the counter. Check for
`virtio-gpu: first present` on serial to confirm that the desktop has submitted
a frame. PCI enumeration alone does not establish which output is in use.

## Selection and transfers

- The launcher removes the default VGA device and adds a non-VGA
  `virtio-gpu-pci`. The image requests probing with `video=virtio`. Supply the
  corresponding device when using a standalone image. Explicit `console`
  takes priority. With any firmware framebuffer, the kernel skips display
  BAR probing. The serial shell takes over when no usable output is available.
- The [PCI resource layer](../api/pci.md) allows a display claim only for this
  identity and boot mode. The kernel starts the device after clock, PCI, thread
  and CPU setup and enables keyboard and pointer input once a display is ready.
  The driver uses modern PCI, direct DMA, two split queues and MSI-X with a
  polling fallback.
- Following [Virtio 1.2 section 5.7](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html),
  query display information, create a B8G8R8X8 resource and bind it to scanout 0.
  Accept a preferred size between 640×480 and 1280×800 at startup, otherwise
  use 1024×768. Acknowledge host display changes on later presentations
  while keeping the guest geometry fixed. The control page and pixels occupy
  a dedicated kernel DMA allocation. Apps use the existing
  [PRESENT](../api/desktop.md) call without access to physical addresses.
- After desktop composition and all row copies, the BSP transfers and flushes
  the dirty rectangle at its destination pitch and offset. One control command
  is outstanding at a time. Check completion length, descriptor, response and
  matching fence ID. The wait limit is two seconds per command.
  The desktop draws the pointer in software and the cursor queue stays idle.
- A failed presentation gets one reset attempt. Only after confirming reset
  and disabling bus mastering can the driver clear the control page. Restore
  features, queues, interrupts and the same geometry, retaining the pixels
  and transferring the full frame. On failure revoke output and exit the
  desktop. The original `init` switches to a [fresh serial input](../api/storage.md).
  Window state does not survive this fallback. If shutdown cannot be confirmed,
  keep the DMA and PCI resources pinned until reboot.

## Automated checks

```powershell
python tools/scenectl.py smoke --virtio-gpu --desktop --usb --cpus 4 --lapic-scheduler --virtio-disk --timeout 100
python tools/scenectl.py smoke --preset release --virtio-gpu --desktop --pic --pci-ports --tsc-clock --timeout 100
python tools/scenectl.py smoke --virtio-gpu --headless
python tools/scenectl.py smoke --headless --gpu-fallback memory
python tools/scenectl.py smoke --desktop --gpu-fallback firmware
python tools/scenectl.py smoke --desktop --gpu-fallback loss
```

1. The first two runs use QMP to verify the sole display controller and sample
   real pixels. After incrementing the counter, pause the VM and reset the
   device through its status register using
   [QTest](https://www.qemu.org/docs/master/devel/testing/qtest.html).
   Verify interrupt counts before and after recovery, terminal glyphs, counter,
   old and new pointer positions, then continue with input, windows and Chinese
   filenames. See the [QEMU modern PCI layout](https://github.com/qemu/qemu/blob/master/hw/virtio/virtio-pci.c).
2. Both the absent device and a device with a 1 MiB host memory limit must
   pass the full COM1 checks. The latter must also return `0x1201`, release
   ownership and restore heap bytes, page tables and free physical pages.
3. With both VGA and non-VGA controllers, retain the firmware display and
   check desktop pixels, keyboard and mouse as usual.
4. After desktop startup, `loss` disables memory decoding and bus mastering on
   this virtual endpoint and triggers a presentation. Check the pinned resources,
   unchanged `init`, command execution, disk I/O and shell restarts over COM1.
   Fault injection is confined to disposable test VMs with ordinary builds.

This stage uses [QEMU's 2D backend](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html).
GPU acceleration, 3D composition, VR Shell, multiple outputs and physical
hardware validation remain open.
