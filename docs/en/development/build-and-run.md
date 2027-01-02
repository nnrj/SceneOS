# Build, run, and bootstrap

## Host tools

- Python 3.10+
- CMake 3.25+
- Ninja
- Clang and LLD
- NASM
- QEMU, required
- Bochs, optional
- Release ISO: xorriso on Linux/macOS or in CI

Diagnose the host:

```text
python tools/scenectl.py doctor
```

Tools outside `PATH` can be selected with `SCENEOS_CMAKE`,
`SCENEOS_NINJA`, `SCENEOS_CLANG`, `SCENEOS_LLD`, `SCENEOS_NASM`,
`SCENEOS_XORRISO`, `SCENEOS_QEMU`, and `SCENEOS_BOCHS`. Each value is an
absolute executable path. On Windows, standard WinGet Links and installation
locations for CMake, LLVM, and QEMU are also detected automatically.

## Project-local bootstrap

```powershell
.\bootstrap.ps1
```

```sh
./bootstrap.sh
```

The current bootstrap downloads only a pinned Limine binary package to
`.scene-sdk/`, verifying its size and SHA-256. It does not install or modify
other host tools, need administrator access, edit the registry or global
`PATH`, update shell profiles, or write system directories.

## Build and run

```powershell
.\build.ps1
.\run.ps1
python tools/scenectl.py smoke
python tools/scenectl.py smoke --page-fault
.\run.ps1 --emulator bochs
```

```sh
./build.sh
./run.sh
python3 tools/scenectl.py smoke
./run.sh --emulator bochs
```

The lower-level interface remains available:

```text
cmake --preset dev
cmake --build --preset dev
python tools/scenectl.py image
python tools/scenectl.py run
```

On Windows, `run` automatically uses QEMU with EDK2 and UEFI virtual FAT
media, preserving one-command execution. `image` uses xorriso to create a
distributable ISO and is intended for Linux/macOS or CI. Bochs currently still
requires an ISO.

SceneOS does not use oscdimg to create its media. The official executable
states that it is licensed only for producing Microsoft-authorized content,
which SceneOS must not assume. `doctor` reports and ignores oscdimg when found.

All generated output stays under `build/<preset>/`. The build does not copy
into NNOS, overwrite source files, or write emulator installation folders.

After relocating the repository, old CMake caches may still refer to absolute
paths in the previous location. Run these commands from the new repository:

```powershell
python tools/scenectl.py build --preset dev --fresh
python tools/scenectl.py build --preset release --fresh
```

`--fresh` uses CMake's cache regeneration to recreate `CMakeCache.txt` and
`CMakeFiles/` for the selected preset, then configures and builds. It does not
clean `.scene-sdk/` or historical logs. `configure` accepts this option too.
Manually cached settings are reset; the current preset and command arguments
determine the new configuration. Ordinary builds do not need `--fresh`.

GitHub Actions installs tools in an ephemeral Linux runner, builds the ISO, and
checks boot progress through the QEMU serial console. This CI environment is
isolated from physical development machines.

## Desktop resolution

```powershell
.\run.ps1 --resolution 1600x900 --usb
python tools/scenectl.py smoke --display-mode --resolution 1366x768 --usb
python tools/scenectl.py smoke --display-mode --resolution 1920x1080
```

The default remains 1024×768. Select 1366×768, 1600×900 or 1920×1080 at boot.
`--resolution` sets both the boot configuration and the QEMU display device.
UI scaling in Settings is independent. QEMU standard VGA shows only 1360 columns
when firmware reports 1366, so the launcher uses virtio-gpu 2D for that size.
VirGL needs standard VGA and supports the other three choices. For a standalone
image the boot mode is a request subject to hardware and firmware support.
Resizing the host window leaves the guest resolution unchanged.

`--display-mode` verifies the actual scanout dimensions, mixed shell text, the
counter at the right, Start at the bottom and pointer clipping and restoration
at the lower right. It then changes only the scale. Compare existing mixed
text, digits and taskbar pixels at 125% and 150%, and click adjacent columns
on either side of the button edge. With PNG support the test saves
`build/<preset>/desktop-<width>x<height>.png` and `desktop-<width>x<height>-150.png`.
Zoom with Ctrl and the keyboard or wheel. The test compares mixed glyph
pixels, wrap and caret positions, including 18 px at 125% and 150%.
See `desktop-<width>x<height>-zoom.png` for the latter. `--bidi` checks
the joined Arabic selection through zoom and reset.
The full `--desktop` sequence still runs at 1024×768.

## Serial rescue mode

```powershell
.\run.ps1 --console
python tools/scenectl.py smoke --console
python tools/scenectl.py smoke --headless
```

Wait for `/ $ ` on QEMU serial, then try `help` or `echo hello | upper`.
Use the [QEMU multiplexer](https://www.qemu.org/docs/master/system/mux-chardev.html)
shortcut Ctrl+A then X to quit. Type ASCII manually on Windows because
the [QEMU stdio backend](https://github.com/qemu/qemu/blob/master/chardev/char-win-stdio.c)
limits keyboard encoding and burst pastes. COM1 itself accepts UTF-8.
Use `image --console` to embed the same boot option in an ISO. Interactive
runs share the project's data disk with the desktop.

Both checks use ordinary builds and disposable disks with a 25-second
default deadline. The first explicitly selects the mode with VGA present.
The second removes VGA and i8042 and retains the default boot configuration.
The harness compares replies on a loopback-only
[QEMU serial connection](https://www.qemu.org/docs/master/system/invocation.html),
covering editing, UTF-8 paths, input overflow, pipes, EOF and shell restart.

## Acceptance signal

`python tools/scenectl.py smoke --smp --cpus 2 --cpu-slots 8 --lapic-scheduler`
configures two online processors and six offline slots. Optional `--cpu-slots`
ranges from `--cpus` through 8. Q35 APIC checks include total and enabled
MADT counts, one IOAPIC and PIT GSI 2. [Routing tests](interrupts-and-time.md)
also include a synthetic dual-controller table.

Select either `.\run.ps1 --virtio-disk` for modern virtio-blk or
`.\run.ps1 --ahci-disk` for a separate SATA controller with the same `/data`
disk. Ordinary boot keeps ATA. Both options work with `image` and
`smoke`. See [firmware variables and disposable disk checks](pci.md).

Run `lspci` in Terminal or the serial shell. `python tools/scenectl.py smoke --pci`
cross-checks bridges, functions and BARs via QMP. Add `--pci-ports` for the
port fallback. See [firmware and PCI](pci.md).

`.\run.ps1 --virtio-gpu` starts the desktop on a QEMU 2D device without VGA.
It works with `--usb`. The default remains the firmware framebuffer.
`python tools/scenectl.py smoke --virtio-gpu --desktop` checks pixels, device
reset and input. See [virtio-gpu checks and serial fallback](virtio-gpu.md).
To test rendering and scaling, use `.\run.ps1 --virgl` with OpenGL and a
VirGL-enabled QEMU. On Windows the launcher uses Python Tk and writes serial
output to `build/<preset>/virgl.log`. See the [display checks](virtio-gpu.md).
When depth rendering is available, press F6 to preview windows. Select with
Left, Right, Tab, Shift+Tab or the wheel, then press Enter. Clicking a preview
activates it immediately. Esc cancels.

`.\run.ps1 --usb` disables i8042 and attaches an xHCI keyboard and tablet.
Use `--usb mouse` for a relative device. `python tools/scenectl.py smoke --desktop --usb`
checks typing, hotplug and pixels. See [USB checks](usb.md).

Use `.\run.ps1 --audio --wav .\sample.wav` with your own 16-bit PCM WAV.
Run `play /share/input.wav` in Terminal. For a file-only test, run
`python tools/scenectl.py smoke --audio`. See [audio checks](audio.md).

Boot with `.\run.ps1 --net` or `.\run.ps1 --net e1000`, then run `net info`.
Use `python tools/scenectl.py smoke --network` to [check traffic on a private link](network.md).
Use `python tools/scenectl.py smoke --automation` to [verify requests, consent and history](automation.md).

The QEMU serial console should report `SceneOS kernel bootstrap`, GDT/TSS/IDT,
bootloader, memory-map, `Local APIC + IOAPIC`, IRQ registration, PIT GSI,
hardware ticks, the HPET/TSC clock source, timer-queue verification, first
physical page, PS/2 keyboard readiness, and framebuffer information. The
boot scene gives way to a mountain backdrop, a white pointer, a taskbar,
Terminal and Counter. The serial log reports `Desktop ready`.

Click inside QEMU to capture input. Terminal starts with focus. Enter
`echo hello | upper` and expect `HELLO` and a fresh prompt. Click **+ 1**
to increment and **Reset** to clear the count. Drag title bars, minimize
or close windows. Caption buttons respond on hover and press. Release outside
to cancel. Use taskbar buttons to minimize, restore or relaunch. Hold left Alt
and press Tab or Shift+Tab. Release Alt to select. If the host intercepts this
shortcut, use F7. Like Ctrl+Alt+Tab it keeps the picker open. Use arrows and
Enter, click a preview or press Esc to cancel. Type `exit` to close the shell and terminal.
See [user programs](user-programs.md) for more commands.

Drag Terminal by an edge or corner to resize. Double-click its title or
use the middle caption button to maximize or restore. Drag the maximized title
down to restore and move. Alt+Space, an app icon click or a title right-click
opens the window menu. Use X to maximize, R to restore, N to minimize or C to
close. M moves and S sizes with arrows. Hold Ctrl for fine steps, Enter to
accept or Esc to cancel. Fixed clients disable sizing commands. The wheel
and Page Up/Down scroll Terminal. Up/Down recalls history and the draft.

Snap Terminal using Win+Left/Right or drag its title to a side. Win+Up or
dragging to the top maximizes. Win+Down restores, then minimizes. Use the
mouse and window menu if the host intercepts the Win key.

`python tools/scenectl.py smoke --resize --resolution 1920x1080 --usb` checks
these controls, shell output reflow and a DPI change while maximized.
Omit resolution and USB for default PS/2 coverage. With PNG support look for
`desktop-<width>x<height>-window-menu.png`, `desktop-<width>x<height>-maximized.png`
and `desktop-<width>x<height>-snap.png` in `build/<preset>/`.
The ordinary resize test allows 120 seconds.

Win+E opens Files and Win+I opens Settings. Win+D and the far-right strip
toggle Show Desktop. Win+Tab keeps the picker open. Win+Space changes layouts.
Win+number selects a task by position. Hold Shift to request a new instance.
Release outside a taskbar or Start menu button to cancel.

Click Start or press Win, Ctrl+Esc or F1, use the arrows and Enter to open another instance.
Type `5+5` in Calculator and click equals to see 10. Use Tab and Shift+Tab
to focus a button and Space to press it.
Alt+F4 closes a window. Press Esc at an Input lost warning.
`python tools/scenectl.py smoke --windows` checks both Win keys, Show Desktop,
Alt+Tab, focus, cancellation, Counter and Calculator button capture,
taskbar buttons, Start, arithmetic and error
recovery, independent instances, rejection of a ninth window and running a new
shell after all clients exit. It drives the ordinary build using PS/2 and
checks pixels with a 75-second default timeout. With PNG support it saves
`build/<preset>/desktop-windows.png`, `desktop-alt-tab.png` and `desktop-controls.png`. Use `--programs` to check invalid
registration, legacy OPEN, ordered overflow and close, and rejection of
incomplete edits. `--thread-wait` checks the position of the input gap.

Run `python tools/scenectl.py smoke --launcher` for Start search, no matches,
keyboard and pointer editing, Win+T, Win+X, canceling a preview close, background
window actions, middle-click launch and 150% picking. Try `--usb tablet` or
`--virgl`. With PNG support inspect `build/<preset>/desktop-start.png`,
`desktop-search.png`, `desktop-taskbar.png`, `desktop-task-menu.png` and
`desktop-start-150.png`.

Run `python tools/scenectl.py smoke --shortcuts` for desktop icons and context
menus. Try `--resolution 1366x768 --virtio-gpu --usb tablet`. Two ordinary boots
share a disposable volume. The first tests occlusion, cancellation, swaps,
double-clicks, keyboard selection, 100% through 150% reflow and two saves.
The host checks the record, journal and both FAT copies. After reboot a
shell write must prevent a stale save. With PNG support inspect
`build/<preset>/desktop-<width>x<height>-icons.png`, `-icon-menu.png` and
`-icons-150.png`.

Open [Files](user-programs.md) with Win+E or from Start. Use F2 to rename,
F5 to refresh and double-click or press Enter to open. Run `python tools/scenectl.py smoke --file-manager` for a
150-second ordinary desktop check with disposable media. Check thumb dragging,
cancellation, wheel selection retention, directory ends, off-screen keyboard
menus, disabled buttons and concurrent writes during scrolling. It checks release
cancellation, double-clicks, navigation, missing paths, focus, selection in
both fields, file addresses across directories, extension handling, right-click
and Shift+F10 targets, disabled commands, explicit confirmation and a stale
deletion after Terminal rewrites the file, previews, Chinese rename, page
changes, read-only handling, copies, moves and cancellation. The host checks
exact binary and text bytes, directory structure, journal, both FATs and all
allocated clusters. With PNG support see `build/<preset>/desktop-files.png`
and `desktop-navigation.png`, `desktop-address.png`, `desktop-file-menu.png` and `desktop-scroll.png` in the same folder.
`--files` also checks a 255-Han-character name in Info and delete confirmation,
editor capacity, alias protection and inherited stable readers. A child replaces
the target directory after the last write. The test requires rejected
publication, both directories empty, staging discarded and a fresh 1301-byte
copy matching the source.

`python tools/scenectl.py smoke --clipboard --timeout 145` uses PS/2 and pixel checks for
selections, transfers across four clients, paste after exit and clearing. Add `--usb`
to use the tablet. Drag across mixed text, wrapped output, combining characters
and scrollback. Check menus, Ctrl+C, double and triple clicks and capture outside
Terminal.
A Han character after 95 ASCII letters crosses a record boundary. The host
verifies the FAT32 name and guest wc counts 108 bytes for the path and newline.
Optional captures include `build/<preset>/desktop-clipboard.png` and
`desktop-selection.png` in the same directory. `--programs`
checks maximum length, invalid fields, sender and token mismatch, duplicates,
queue pressure and timeout.

`python tools/scenectl.py smoke --drag-drop` checks real pointer and key input,
cancellation, unsupported clients, spaces in paths, stale listings, collisions,
cross-window drops, file clipboard and moving a subtree. The host checks six
entries, seven clusters and both FATs. Default timeout is 75 seconds. The optional
preview is `build/<preset>/desktop-drag.png`. `--programs` also checks a 1023-byte
path, fragment order, occlusion, peer identity, timeout and queue pressure.

`python tools/scenectl.py smoke --bidi` switches to AR and checks contextual
forms, four lam-alef combinations, marks, joining controls, visible directional
controls, Hebrew, numbers and bracket mirroring. Check logical clipboard order
across a visually split selection, redirection, cat, preview and rename, then
check both FATs and the original UTF-8 from the host. Optional screenshot is
`desktop-bidi.png`. `--programs` defaults to 25 seconds. User space verifies
Unicode 16 BidiTest (770,241 directional cases) and BidiCharacterTest (91,707)
through L2, plus malformed drawing requests and clipping.

`python tools/scenectl.py smoke --phrases` checks full and partial matches,
explicit boundaries, independent paging, undo and mouse selection on the
ordinary desktop. After shell redirection and preview and rename in Files,
the host checks 你好世界 followed by newline in 背景 and both FATs.
Optional capture is `desktop-phrases.png`. `--programs` checks all 48,068 entries
for 38,592 spellings and the maximum candidate count.

`python tools/scenectl.py smoke --codepoints` drives PS/2 input and compares
four glyphs against the original bitmaps. It checks invalid surrogates, focus
changes, preview correction, mixed widths, selection and paste. After a shell
write and Files preview and rename, the host verifies the long name, contents
and both FAT copies. Check original decomposed bytes, Hangul composition and
joined pictographs. Optional screenshot in `build/<preset>/desktop-unicode.png`.
Default timeout is 75 seconds.

`--programs` runs all 1,093 Unicode 16 grapheme cases and NFC assertions on
all 19,965 normalization cases in user space. It also verifies backspace,
long clusters and full-row reflow. `--files` tests accents at a page boundary
and long sequences in a maximum preview. Ordinary archives omit the test vectors.

`python tools/scenectl.py smoke --settings` boots the same disposable disk
twice with a default limit of 75 seconds per boot. Check half-speed clicks at
125%, saving again at 150%, Terminal damage, Files colors and record bytes.
After restart check German input, defaults and refusal to overwrite external
data. Check draft preservation across F8 and F9, Ctrl+S and close from the
caption, Alt+F4 and the task menu for a minimized window. Verify Cancel,
Discard, cross-button release, Save and conflict recovery. See
`build/<preset>/settings-first-boot.log`, `desktop-settings.png` and `desktop-confirm.png`.
`--programs` tests authorization, versioning, record corruption and coordinate
bounds. `--files` tests competing writes.

`python tools/scenectl.py smoke --desktop` drives the ordinary build with a
75-second default timeout. This host-only option excludes other focused tests
and accepts `--preset release`, `--pic` and `--tsc-clock`. The runner injects
PS/2 input through QEMU Monitor. It checks pipeline output, FAT32 readback after move and copy,
counter and prompt glyphs on the 1024×768 display. It also verifies pointer
motion, clicks, dragging, minimize, restore, close, reap and relaunch.
Pinyin enters `你好` twice to save and reopen the same file. Glyph checks cover
both the path and the resulting contents. The latest raw frame is
`build/<preset>/desktop-check.ppm`. QEMU with PNG support also saves the
incremented view as `desktop-clicked.png` and the candidate panel as
`desktop-pinyin.png`. Pixel checks cover Pinyin paging, keyboard and mouse
selection, double-width editing, Chinese pipe output and focus changes.
See the [window protocol](../api/desktop.md). Packaging verifies the five
`third_party/text` assets offline. Run `python tools/text_assets.py` separately
to check them. See [third-party data](../../../THIRD_PARTY.md) for pinned
sources and rebuilding from cache.

Run `python tools/scenectl.py smoke --keyboard --timeout 15` for the automated
input acceptance test. QMP drives A, special sequences, lock and keypad keys in
a headless VM. Checks cover IRQ1 key events, modifiers, LED ACKs and zero loss.

Run `python tools/scenectl.py smoke --mouse --timeout 10` for the matching
pointer test. It sends relative motion through QEMU Monitor and requires an
IRQ12-delivered pointer event. Neither input self-test changes the normal
interactive build configuration permanently; the next configure selects the
requested options explicitly.

Use `python tools/scenectl.py smoke --mouse-explorer --timeout 15` to test
default ID 4 probing, five buttons and both scroll axes. Substitute
`--mouse-wheel` to stop at ID 3 or `--mouse-basic` to skip probing and require
ID 0. All modes check negotiation and decoding before staged injection.
Add `--pic`, `--tsc-clock` or `--preset release`. Other focused tests are
mutually exclusive. `SCENEOS_MOUSE_PROTOCOL_SELF_TEST`, `SCENEOS_FORCE_BASIC_MOUSE`
and `SCENEOS_FORCE_WHEEL_MOUSE` default to OFF. Ordinary boot follows device
capabilities. `--desktop` also injects wheel and available side buttons over
QMP and checks the resulting digits on screen.

Run `python tools/scenectl.py smoke --text-input --timeout 15` for text
translation. It checks four layouts, dead keys and all UTF-8 scalars, injects key groups and
requires `aAAa!b Z` with no queue loss. Add `--pic`, `--tsc-clock`, or
`--preset release` for compatibility/optimized paths. `--text-input` is mutually
exclusive with other focused self-tests; `SCENEOS_TEXT_INPUT_SELF_TEST` defaults
to OFF. Input injection follows serial readiness markers and cleans up its
QEMU process on faults or failed waits. A normal `build` or `smoke` disables all
self-tests; direct `cmake --build` retains the cached configuration. See
[input core and PS/2](input-and-ps2.md).

Run `python tools/scenectl.py smoke --threads --timeout 15` for three rounds of
96 workers in total, covering order, registers, independent stacks, growth,
shrinkage, allocation rollback, exit and page reclamation.
`python tools/scenectl.py smoke --thread-guard --timeout 15`
requires an expected page fault after a real worker writes its guard page.
Both modes are mutually exclusive with other focused tests and support `--pic`,
`--tsc-clock`, and `--preset release`. `SCENEOS_THREAD_SELF_TEST` and
`SCENEOS_THREAD_GUARD_SELF_TEST` default to OFF. Scheduler initialization starts
with only bootstrap. `--threads` also checks weighted dispatch, priority changes,
timer progress, nested scheduling exclusion and TSS RSP0 selection and restoration.
See [kernel threads](kernel-threads.md).

`python tools/scenectl.py smoke --thread-wait --timeout 15` checks wait queues,
timeouts, cancellation and blocking input. Keyboard, motion, wheel, and button injections
start only after the worker is BLOCKED; IRQ wakeup must deliver seven events,
including one pre-buffered synthetic event. A separate phase checks queue growth,
rollback, overflow and idle reclamation. PIC/TSC/Release are supported, and
the mode excludes other focused tests. `SCENEOS_THREAD_WAIT_SELF_TEST` defaults
to OFF. This does not enable preemptive scheduling.

`python tools/scenectl.py smoke --thread-idle --timeout 15` tests idle, deadline
wakeups, bounded dispatch and software timer growth failure, cancellation,
preemption and reclamation. PIC/TSC/Release are supported.
`SCENEOS_THREAD_IDLE_SELF_TEST` defaults to OFF. Ordinary boot also enters idle
and reports `BSP idle interrupt wakeup: verified` on a wake with PIT progress.
The desktop owns display updates in user space.

`python tools/scenectl.py smoke --thread-preempt --timeout 15` checks optional
PIT worker preemption, weighted busy workers, deferral, timeout, keyboard IRQs
and memory isolation. PIC/TSC/Release
are supported. Other focused tests are mutually exclusive.
`SCENEOS_THREAD_PREEMPT_SELF_TEST` defaults to OFF. Ordinary boot enables preemption
before running user programs.

`python tools/scenectl.py smoke --physical --timeout 20` checks [early reservations
and contiguous pages](../api/physical.md), fragmentation, exhaustion and recovery.
PIC, TSC and Release are supported. Other focused tests are excluded.
`SCENEOS_PHYSICAL_SELF_TEST` defaults off.

Use `.\run.ps1 --cpus 4` or `python tools/scenectl.py run --cpus 4` for the
ordinary four-CPU QEMU desktop. The default is one CPU. Choose 1 through 8.
PIC fallback only activates the BSP. Smoke accepts the same option, for example
`python tools/scenectl.py smoke --cpus 4 --desktop`, which checks how many
processors copied pixels. The default timeout for multiple CPUs is 25 seconds
per boot or 75 seconds for the desktop.

In Terminal try `cpu`, `cpu 1 cpu` and `cpu 1 calc 1+2` with multiple CPUs.
`python tools/scenectl.py smoke --process --cpus 4` checks migration and faults.
`python tools/scenectl.py smoke --shell --cpus 2` checks pinned children and pipes.

`python tools/scenectl.py smoke --smp` checks [concurrent allocation and TLB
shootdowns](early-exceptions-and-memory.md), cross-CPU time, [scheduling, migration,
load distribution, timer recovery and reclamation](kernel-threads.md). Add
`--accel whpx` or `--accel kvm` where supported. It defaults to four CPUs, requires
at least two and needs APIC. TSC and Release are supported. Other focused
tests are excluded. `SCENEOS_SMP_SELF_TEST` defaults off.

`python tools/scenectl.py smoke --heap --timeout 20` checks [heap](../api/heap.md)
rollback across page tables, tail reclamation, invalid releases, the 16 MiB
boundary, multi-page slab growth and empty-page release. File and shell tests
also check process and file caches after init is reaped.
PIC, TSC and Release are supported. Other focused tests are excluded.
`SCENEOS_HEAP_SELF_TEST` defaults off.

`python tools/scenectl.py smoke --address-space --timeout 15` checks private
tables, scheduling, reclamation and cross-page copies. PIC, TSC and Release
are supported. Other focused tests are excluded. `SCENEOS_SPACE_SELF_TEST`
defaults off. See [address spaces](early-exceptions-and-memory.md).

`python tools/scenectl.py smoke --ring3 --timeout 15` runs two rounds of built-in
user code and checks hardware stack switching, PIT return, four page faults and
cleanup. Combine it with `--pic`, `--tsc-clock` or `--preset release`. It excludes
other focused tests. `SCENEOS_RING3_SELF_TEST` defaults to OFF. Ordinary builds
omit the test gate and payload. See the [Ring 3 test](ring3.md).

`python tools/scenectl.py smoke --process --timeout 15` checks user preemption,
system calls, wait, fault isolation and cleanup. PIC, TSC and Release work
with this exclusive mode. `SCENEOS_PROCESS_SELF_TEST` defaults off.
See the [process API](../api/process.md).

With hardware virtualization available, run
`python tools/scenectl.py smoke --process --accel whpx --timeout 20` on Windows
or substitute `--accel kvm` on Linux. Both rounds must deliver DIVSD #XM and
LDMXCSR #GP. Hardware runs have no fallback. The same acceleration options
work with `--programs` to check TLS, guard faults and parent-child isolation.
Default [TCG](https://github.com/qemu/qemu/blob/master/target/i386/tcg/fpu_helper.c) on local QEMU 11.0.50 missed both.
For each trap the software run warns only if both rounds report the precise
alternative result, either positive infinity with ZE set or successful readback
of the reserved bit. Other discrepancies fail the test.

`python tools/scenectl.py smoke --ipc --timeout 15` exercises interprocess
messages, blocking on full queues, revocation, timeouts, cross-page buffers
and peer exit. PIC, TSC and Release work with this exclusive mode.
`--ipc --cpus 8` requires direct sends and receives on every CPU, wakes
all eight waiters and checks process and thread slot reclamation. Use
`--ipc --cpus 4 --accel whpx` or `--accel kvm` for a hardware-backed run.
`SCENEOS_IPC_SELF_TEST` defaults off.

In Terminal try `pkg install /share/units2.spk`, then `pkg run units 68 f c`
for 20. Import your own package as read-only `/share/input.spk` via
`.\run.ps1 --package FILE`. Run `python tools/scenectl.py smoke --packages --timeout 75`
for two boots on a disposable disk to check [packages and rollback](packages.md),
coexisting runtimes and interrupted publication.

Ordinary boot loads `/bin/init` and `/bin/echo` from a read-only boot filesystem.
Init then runs the desktop. `python tools/scenectl.py smoke --programs --timeout 25`
also checks image rejection, anonymous memory limits and guard faults,
user child IPC, fault exits and orphan reaping.
PIC, TSC and Release work with this exclusive mode. `SCENEOS_PROGRAM_SELF_TEST`
defaults off. See [user programs](user-programs.md).

`python tools/scenectl.py smoke --block --timeout 15` recreates the dedicated
`build/<preset>/block-test.raw` disk, replacing that test file. PIC, TSC and
Release are supported. `SCENEOS_BLOCK_SELF_TEST` defaults off and excludes
other focused modes. See [storage](../api/storage.md).

QEMU run creates a 64 MiB FAT32 disk at `build/<preset>/data.raw` on first use
and reuses it. Back up this file before removing the build directory. Smoke
uses independent disposable media. `--files` and `--shell` default to 45 seconds per boot.
Check all assertions once init is reaped and an idle wake is recorded.
`python tools/scenectl.py smoke --files --timeout 45`
boots twice on `files-test.raw`, allowing 15 seconds per boot. User code checks
descriptors, directory growth and slot reuse, deletion, truncation, append,
inheritance and busy references. After each boot the host checks the tree,
dot entries, both FATs, file contents, cross-links and unreachable clusters.
The first log is `files-first-boot.log`. This focused mode defaults off and
supports PIC, TSC and Release. `--block` adds in-memory checks for a failed
directory write, disk-full rollback, damaged parent entries and mirror mismatch.
The fragmented file follows clusters 5, 7, 6. A read across all three needs
one mirrored FAT sector pair and a second read in the same cluster needs none.
Checks include a bad second link in that pair, a failed extension, truncation
and rewrite through another handle, and exhausted volume revisions.
Dev starts on a legacy disk and Release on a new one. Only after the first
verification, the host injects an interrupted four-sector batch and an outstanding
14-cluster release into the test disk. Reboot must replay, resume, clear the log
and pass host checks. `--files` also checks ancestry and competing processes
publishing to one name. After a child replaces an entry with one of the same
name and size, stale delete, rename and truncate attempts must return -11.
Readback must retain the replacement. An equal-size rewrite also invalidates
the old selection. `--block` disconnects its memory disk at every write
and flush during moves, growth, deletion, truncation and directory creation.
It checks interrupted recovery, damaged headers and images, duplicate and
out-of-range LBAs, backup mismatch and transient errors. Injected block failures
are expected along with the successful recovery markers.
Long name tests cover 255 UTF-16 units, exact 13-unit boundaries, split surrogate
pairs, two-digit aliases, reuse across three fragmented clusters and damaged records.
The host separately decodes UTF-16 and verifies aliases, 29 files and directories,
18 clusters and both FAT copies after each boot. `--programs` rejects an oversized
argument and checks a full 16-entry argument vector inside the child.
Run `python tools/scenectl.py smoke --block --slow-disk --timeout 20` for delayed writes.

Launch `.\run.ps1 --source .\example.c`. In Terminal run
`cc /share/input.c /data/app.spk app 1`, `pkg install /data/app.spk` and `pkg run app`.
Use `python tools/scenectl.py smoke --toolchain --timeout 600` for
[native bootstrap checks](native-compiler.md). The first boot saves `toolchain-first-boot.log`.
Host LLD relinks `bin/scene-kernel-rebuilt.elf` with all seven guest assembly objects.
After verifying its entry and four load segments, the second boot runs this kernel
with a guest-built shell and compiler from a temporary archive. It rebuilds the
static compiler from the original tree, the shell, `mkinit` and seven assembly objects.
In all, `user.sh` builds 23 static programs. `utests.sh` adds five test builds of
`init` and one of `netd`. Checks cover map capacity, code relocations, copies, moves, collisions and
removal in Chinese directories. The kernel build compiles the original `ranges.c`,
`memory.c`, `utf8.c`, `framebuffer.c`, `acpi.c`, `hpet.c`, `madt.c`, `irq.c`, key state,
PS/2 controller, protocols and input drivers, COM1, PIT, log, console, TSC,
monotonic clock, local timer, timer queue, memory guard, physical page allocator, x86-64 page tables, slab allocator, kernel
heap, input queue, text translation, archive index, ELF loader, private memory regions,
SMP startup, parallel dispatch, thread scheduling, context initialization, exception and interrupt dispatch, GDT and TSS setup, APIC control, PCI configuration and enumeration, device resource management, the block service, ATA, the virtio PCI transport, virtio-blk, AHCI, virtio-rng, virtio-net, e1000, the NIC service, HDA driver and mixer, xHCI, USB input service, HID decoder, keyboard layouts, display service, virtio-gpu, VirGL, FAT names, journal, FAT32, VFS, processes, IPC, requests, system calls, program launch, kernel entry and the Limine adapter.
All 72 C objects and seven assembly objects are guest outputs listed in
`/share/sdk/kernel.rsp`. Verify the three request sections and CPU startup callback in
`limine.o`. Compare the kernel with a relink using an archive for two assembly objects.
Tests cover memory, ranges, UTF-8, graphics, ACPI,
interrupts, input, timing, atomics, structure arguments and returns in both directions with
Clang. A separate 128-object link with a sparse callback table and empty objects precedes boot filesystem packaging.
Inspect `toolchain-second-boot.log` and `toolchain-second-boot.raw`.
For boots three through forty, LLD combines the 72 guest C objects and seven
assembly objects from boot two with the kernel tests.
Compare entry flags with `kernel/kernel-defines.txt`. Boot with the normal `kmain.o`
or one of 17 specialized entries. SMP requires the local APIC scheduler. The local
timer test begins with PIT scheduling. Other entries follow `--lapic-scheduler`.
PIC preemption uses the thread preemption entry and a separate PIC interrupt object.
Check reservations, contiguous allocation, fragmentation, exhaustion and recovery
in `toolchain-physical-boot.log`. Inspect `toolchain-address-space-boot.log`
for shared branches, rollback, cross-page copies and preemption across roots.
Only address space and program tests use `PTSPACE.O` and `PTPROG.O` respectively
from the second boot disk. Other kernels use `PAGING.O`. Inspect
`toolchain-threads-boot.log` for 96 workers and reclamation, and
`toolchain-thread-preempt-boot.log` for weighted and deferred preemption and
input wakeups. Only the SMP test replaces `THREAD.O` with `THRSMP.O` to
exercise remote wakeups before the stack switch. Check slab reclamation,
timer growth and SMP allocation and preemption with at least four CPUs and
no HPET in the SMP run. Inspect `toolchain-heap-boot.log`,
`toolchain-thread-idle-boot.log` and `toolchain-smp-boot.log`.
Inspect `toolchain-process-boot.log` for x87, MMX, XMM, FS and GS isolation during
preemption. On Windows with WHPX, run
`python tools/scenectl.py smoke --toolchain --virtio-disk --accel whpx`
to require DIVSD #XM and LDMXCSR #GP in both rounds. Use `--accel kvm` on Linux
with KVM. Only the process test and the eight-CPU APIC mailbox test use
hardware acceleration. Other boots use TCG. In a default TCG run, only the known alternative result in both rounds
can produce a warning instead of a trap verification failure.
Check archive capacity and rollback, ELF loading, TLS guards, anonymous page isolation,
input wakeups and subscriptions, and
text input in `toolchain-programs-boot.log`, `toolchain-thread-wait-boot.log`
and `toolchain-text-input-boot.log`.
`toolchain-exception-boot.log` checks breakpoint vector 3 on IST4. Only this test uses
`IDTIST.O`. Check supervisor write faults at `0xffffd00000000000` and
`0xffffc10000000000` in `toolchain-page-fault-boot.log` and
`toolchain-thread-guard-boot.log` respectively. All three halt after the expected exception.
`toolchain-pic-boot.log` uses `INTSPIC.O` to force the 8259A PIC and check PIT preemption
and keyboard IRQ wakeups.
Inspect `toolchain-lapic-timer-boot.log` for eight MADT slots, the enabled CPU count,
one-shot and periodic delivery, pending interrupt drain and PIT recovery.
Check ECAM and CF8/CFC against QMP in `toolchain-pci-boot.log` and
`toolchain-pci-ports-boot.log`. Check functions, BARs, MSI-X ownership and restoration,
xHCI removal and restart. Inspect `toolchain-block-ata-boot.log`,
`toolchain-block-virtio-boot.log` and `toolchain-block-ahci-boot.log` for slow writes,
queue cancellation, flushing, readback and full disk comparison on at least four,
two and two CPUs respectively. The last two also inject I/O errors. PCI and block tests
use `PCITEST.O` and `BLKTEST.O` respectively. Ordinary kernels use `PCICFG.O` and `BLOCK.O`.
Also inspect `toolchain-block-virtio-pic-boot.log` and `toolchain-block-ahci-pic-boot.log`.
Both combine `BLKTEST.O` and `INTSPIC.O`, force CF8/CFC, require CPU mask 1 and zero
completion interrupts and repeat the same recovery and full-disk checks.
Inspect `toolchain-network-virtio-boot.log`, `toolchain-network-e1000-boot.log` and
the corresponding `-pic-boot.log` files. Network boots add `/bin/net_test` and use an
isolated Ethernet peer. Require MSI-X for four-CPU virtio-net and polling for e1000
and both PIC boots. Check short virtio-rng reads, DHCP, DNS, TCP retransmission,
FAT32 files and DMA release.
Inspect `toolchain-audio-boot.log` and `toolchain-audio-pic-boot.log`. Both boots
use `AUDTEST.O`, `/bin/audio_test` and WAV fixtures. Expect at least 30 completion
interrupts with MSI on at least four CPUs and zero with PIC polling. Both runs require
at least 20 periods with concurrent producers. Keep `toolchain-audio.wav` and
`toolchain-audio-pic.wav` to review frame counts, channels and ordering for saturation,
gain and two resampling cases.
Inspect `toolchain-usb-pic-boot.log`. With i8042 disabled, use a USB keyboard and
relative mouse over CF8/CFC with the PIC. Check the lock LED and reconnect each
device separately. Expect zero interrupts on all three announcements. The normal
USB desktop uses an absolute pointer and requires MSI-X counts to rise after each reconnect.
Inspect `toolchain-gpu-pic-boot.log`. Boot 33 uses PS/2 and the PIC. Expect zero
completion interrupts on the initial 2D scanout and after reset.
For boots 34 and 35 inspect `toolchain-files-first-boot.log` and `toolchain-files-boot.log`.
Check file I/O, Unicode names and directory operations on the same disposable disk.
Interrupt a cluster release between boots. Require four restored sectors,
14 remaining clusters freed and both FAT copies verified after reboot.
Inspect `toolchain-shell-boot.log` for redirection, pipe EOF, shared offsets and
cleanup on boot 36. File and pipe I/O and archive reads must cover all online
CPUs, at least two.
For boots 37 and 38 inspect `toolchain-ipc-boot.log` and `toolchain-ipc-pic-boot.log`.
Expect send and receive mask 255 with eight CPUs and 1 under PIC without HPET,
using the calibrated TSC. Check ordering of eight blocked senders and receiver
exit on both boots. For boots 39 and 40, inspect `toolchain-packages-first-boot.log`
and `toolchain-packages-boot.log`. Check installation, rejected upgrades and runtime
binding. Recover two sectors after an interrupted version switch, then verify
history, rollback and both FAT copies.
Boots 41 through 47 use the same verified `bin/scene-kernel-native.elf` and
`bin/initramfs-native.cpio`. Check APIC, PCI ECAM, IRQ registration, monotonic
clock progress and the online CPU count. Test COM1 without HPET for calibrated
TSC fallback, then with HPET. Verify DHCP and loopback TCP on two restricted
user networks. Exercise Counter with PS/2, USB and 2D virtio-gpu with MSI-X.
Inspect `toolchain-tsc-boot.log`, `toolchain-serial-boot.log`, `toolchain-serial-virtio-boot.log`,
`toolchain-serial-e1000-boot.log`, `toolchain-ps2-boot.log`,
`toolchain-usb-boot.log` and `toolchain-gpu-boot.log` respectively.
With host OpenGL, add `--toolchain-virgl` to `--toolchain` and inspect
`toolchain-virgl-boot.log` and `toolchain-virgl-loss-boot.log`. The USB boot checks
depth before and after reset. The PS/2 boot checks firmware fallback, focus and
application use after renderer loss. Both exercise eleven layers and eight live
previews. The last serial log is also available as `serial.log`.
To try it manually, use `python tools/scenectl.py run --kernel-sdk`.
In Terminal, with all output paths free, run `sh -e < /share/sdk/kernel.sh`,
`sh -e < /share/sdk/user.sh` and
[`mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map`](user-programs.md).
The outputs are `/data/kernel.elf` and `/data/boot.cpi`. The active media stay unchanged.

In Terminal run `abi` to inspect the host ABI. `abi 51` prints `implemented`
(exit 0), `abi 127` prints `absent` (exit 1), invalid numbers exit 2.
`python tools/scenectl.py smoke --shell --timeout 45` checks
[historical programs and ABI](../project/compatibility-policy.md), dynamic linking, TLS,
the user shell, command streams, three-stage pipes, FAT32 redirection, binary copies, moves
and collisions. PIC, TSC and Release
work with this exclusive mode. See [user programs](user-programs.md).

`python tools/scenectl.py smoke --clock-check --timeout 10` validates CPUID
frequency decoding and diagnostic boundary cases. Add `--tsc-clock` to test
the TSC fallback with these checks. Actual CPU diagnostics and synthetic edge
cases are reported separately; see [interrupts and time](interrupts-and-time.md).

Start local dispatch with `.\run.ps1 --lapic-scheduler`, optionally adding
`--cpus 4`. Configure, build, image, run and smoke all accept the option.
`SCENEOS_USE_LAPIC_SCHEDULER` defaults off. Serial reports `Scheduler timer: Local APIC`
on selection or PIT on PIC fallback. Check workers with `smoke --thread-preempt
--lapic-scheduler` and the desktop with `smoke --desktop --lapic-scheduler`.

The focused test also verifies dispatch and wakeup with IRQ0 masked and
watchdog recovery after restoring IRQ0.

```powershell
python tools/scenectl.py smoke --lapic-timer --timeout 10
python tools/scenectl.py smoke --lapic-timer --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --pic --timeout 10
python tools/scenectl.py smoke --preset release --lapic-timer --timeout 10
python tools/scenectl.py smoke --keyboard --pic --timeout 15
python tools/scenectl.py smoke --mouse --pic --timeout 10
```

The first command calibrates against HPET. `--tsc-clock` selects PIT calibration
with the TSC monotonic source. `--pic` forces the 8259A path: the local timer
must report unavailable while PIT/input still work. That flag can combine with
input or clock modes; `--lapic-timer` is exclusive with other focused self-tests.
`SCENEOS_LOCAL_TIMER_SELF_TEST` and `SCENEOS_FORCE_PIC` both default to OFF.
scenectl explicitly sets every test/force option on each configuration. A
normal `build` or `smoke` restores defaults after testing; direct `cmake --build`
retains cached options. Any `[PANIC]` makes smoke fail. CI configuration covers
HPET/PIT local-timer checks, PIC fallback, and input compatibility paths.
