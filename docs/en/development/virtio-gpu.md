# virtio-gpu display and VirGL rendering

Ordinary boot uses the firmware framebuffer. Start QEMU with
`.\run.ps1 --virtio-gpu`, optionally adding `--usb --cpus 4 --virtio-disk`.
In Terminal, run `lspci` and look for
`0000:00:08.0 1af4:1050 038000 virtio-gpu`. Try `echo hello | upper`,
move the pointer, drag a window and click the counter. Check for
`virtio-gpu: first present` on serial to confirm that the desktop has submitted
a frame. PCI enumeration alone does not establish which output is in use.

## 2D selection and transfers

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
  Accept a preferred size between 640×480 and 1920×1080 at startup, otherwise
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

## 2D automated checks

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

The 2D path uses [QEMU's 2D backend](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html).

## Off-screen VirGL rendering

Run `.\run.ps1 --virgl`, optionally with `--usb --cpus 4`. Press F1, Up, Enter
to open Settings. Apply 125% or 150%, move the pointer, drag windows and run
commands. At 1024×768 the serial marker `VirGL rendered logical width` reports
1024 at every UI scale because the desktop submits native pixels.
`--virgl --programs` also exercises PRESENT_SCALED and COMPOSE with logical
widths of 819 and 682 at the bottom right. A GLSL version alone only
confirms capability discovery.

- Keep standard VGA and add `virtio-gpu-gl-pci` in slot 8. With `video=virgl`,
  require the firmware buffer at VGA BAR0 in BGRX order, up to 1920×1080.
  Check the VIRGL feature, 308-byte v1 capabilities, GLSL 130 or higher,
  triangle support, RGBA8 sampling and rendering. VGA survives a failed probe.
- Use the [VirGL command format](https://android.googlesource.com/platform/external/virglrenderer/+/68429e8e1106d0861d9f9f180583bd8381b8bf96/src/virgl_protocol.h) for a private context, two textures
  and a vertex buffer. Only kernel-defined [TGSI shaders](https://docs.mesa3d.org/gallium/tgsi.html) and
  resource handles reach the device. The desktop supplies clipped layers via
  [COMPOSE](../api/desktop.md) or precomposed rectangles via PRESENT and
  PRESENT_SCALED. Upload one source at a time,
  clip the covering triangle with a scissor and fetch texels using the
  same integer mapping as pointer hit testing, even for partial updates.
- [QEMU VirGL processing](https://github.com/qemu/qemu/blob/master/hw/display/virtio-gpu-virgl.c) includes asynchronous completion.
  Serialize commands, waiting on individual upload, draw and readback fences.
  Use separate DMA regions. Poison and check two corners and a sample per
  layer before copying to VGA at its own pitch. These samples cover only part
  of the rendered frame. Each command has a two-second timeout. Rebuild once and
  replay the damaged region. On failure detach the renderer, quarantine DMA
  if reset is uncertain and retry from the original desktop image in software.
  Input and display permissions survive.
- Windows needs QEMU with VirGL, EGL and OpenGL support, plus Python Tk.
  The launcher selects the [ANGLE backend](https://chromium.googlesource.com/angle/angle/+/refs/heads/main/src/libANGLE/Display.cpp) via
  `ANGLE_DEFAULT_PLATFORM=gl` only for QEMU. It [passes a local socket over QMP](https://github.com/qemu/qemu/blob/master/qapi/misc.json)
  and uses [RFB 3.8](https://www.rfc-editor.org/rfc/rfc6143.html) for VGA and input without a listening VNC
  port or host clipboard integration. Close the window to stop the VM.
  See `build/<preset>/virgl.log` for serial output. Local QEMU 11.0.50 still
  prints two ANGLE `texImage2D 0x00000501` diagnostics at startup. Check the
  actual pixels, serial results and input tests as well.
- Interactive Linux uses GTK GL. Automated runs default to EGL. CI builders
  without a render node use `SCENEOS_VIRGL_DISPLAY=sdl`,
  `LIBGL_ALWAYS_SOFTWARE=1` and `xvfb-run -a`.

```powershell
python tools/scenectl.py smoke --virgl --desktop --usb --cpus 4 --lapic-scheduler --virtio-disk
python tools/scenectl.py smoke --virgl --settings
python tools/scenectl.py smoke --preset release --virgl --settings --usb --gpu-fallback loss
python tools/scenectl.py smoke --preset release --virgl --desktop --gpu-fallback loss
python tools/scenectl.py smoke --virgl --windows --usb --cpus 4 --lapic-scheduler
python tools/scenectl.py smoke --preset release --virgl --windows --gpu-fallback loss
python tools/scenectl.py smoke --virgl --programs
```

Allow 240 seconds per boot by default. Check both PCI displays, actual pixels and serial output. On Windows
`--desktop` also checks pixels, key events and pointer movement through the
launcher's private display channel. Reset the second device after incrementing
the counter or saving 150% scale on the first boot. Require one recovery and
continued interaction. With `loss`, disable memory decoding and bus mastering
on the renderer instead. Require further commands to work in software without a
desktop restart. The second Settings boot checks persistence and file conflicts.

COMPOSE draws the wallpaper, transparent decorated windows, desktop controls
and pointer back to front. Each new upload reuses a source texture after the
previous draw fence. [Gallium blend factors](https://dri.freedesktop.org/doxygen/gallium/p__defines_8h.html)
use straight alpha. The destination stays on the device until one readback of
the damaged region. Pointer movements recompose the old and new footprints.
Sensitive review screens use a separate opaque full-screen image.

`--windows` checks the exposed Terminal, shadow and opaque Calculator pixels,
then eight clients and eleven layers. Reset or disconnect the renderer and
verify focus cycling, process collection and commands in a reopened Terminal.
`--programs` checks invalid lists and a fault in the second source followed by
a fresh frame. No speedup has been established.

## F6 perspective window switcher

Run `.\run.ps1 --virgl`. Press F6 to preview windows, including minimized ones,
using their most recent committed contents. Left, Right, Tab, Shift+Tab, F6 and
the wheel change selection. Enter confirms. Clicking a visible window activates
it directly. Esc or a click on the background cancels. Clients receive no
keystrokes during selection. An input gap, a consent review or a stale process
cancels the preview. The Alt+Tab and F7 picker also works on software displays.

- [PROJECT](../api/desktop.md) creates a Z16 target on demand. Some devices
  list the format only as sampleable. Draw a small near plane before a larger
  far plane and read back both the overlap and the exposed part. Failure disables
  projection and triggers recovery of the ordinary pipeline. A device reset
  requires creation and verification of a new depth target.
- The kernel encodes vertices using integers. Each upright window uses two
  triangles with clip coordinates (x, y, d−1024, d). The GPU handles perspective
  division, texture interpolation and depth comparison. The desktop submits
  the central window first, then successive pairs of side windows. Picking
  inverts the projection at the physical pixel centre in near-to-far order.
  The base and pointer surround the projected batch.
- `--virgl --windows` checks overlap pixels and picking, selection, cancellation,
  restoration of a minimized client and reset with eight visible previews.
  Add `--gpu-fallback loss` to verify cancellation and focus on disconnect.
  `--virgl --programs` checks invalid geometry and a fault in the last overlay.
  Direct scanout, multiple outputs, free viewpoints, stereo, tracking, hardware
  validation and VR Shell remain open.
