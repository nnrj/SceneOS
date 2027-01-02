# SceneOS

SceneOS is an experimental x86-64 desktop operating system. Its native
environment combines Unix-style command-line semantics, a first-class
Windows-style desktop experience, and a structured automation interface for
AI agents.

[系统架构](docs/zh/project/architecture.md) · [源码与内置应用索引](docs/zh/development/repository-layout.md) ·
[Architecture](docs/en/project/architecture.md) · [Source and app index](docs/en/development/repository-layout.md)

Ordinary QEMU boot opens **Terminal** and **Counter** with a visible mouse
pointer. Type `echo hello | upper` and press Enter to run two ELF64 programs
and see `HELLO`. Click **+ 1** or **Reset**, drag the title bars, or press Alt+Tab
to switch windows. If the host intercepts Alt+Tab, press F7 and choose a
preview with the arrow keys and Enter. Click an active task to minimize it. Type `exit` to close the shell and click Terminal on the
taskbar to launch a fresh session. Click **Start** or press **Win**, **Ctrl+Esc** or **F1** for
Files, Calculator, Settings or another instance. In **Files**, double-click or press
Enter to open. Use Alt+Left and Alt+Right for history, Alt+Up for the parent,
Ctrl+Shift+N for a new folder and Alt+Enter for details. Press Ctrl+L or Alt+D
to type a path. F2 selects the name without its extension.
Scroll the list with the wheel or scrollbar without moving the selection.
Home and End jump to the first and last entries. Ctrl+C copies a path from the list.
Paste with Ctrl+V in Terminal or review a transfer in another folder.
Right-click a row, empty list space or a field for the relevant menu. Press
Shift+F10 for keyboard access. Drag a file onto a folder to copy or move it. See [file controls](docs/en/development/user-programs.md#file-manager).
Tab and Shift+Tab move between controls. Try Space to activate a focused
button. In Files, Counter, Calculator or Settings release on the same button to
activate it, or drag off it to cancel. Alt+F4 closes the focused window. See [Quick start](#quick-start).

Double-click a desktop icon or select it and press Enter. Drag to move or
swap. Right-click the background to arrange icons, hide them or save the
layout. See [desktop shortcuts](docs/en/development/user-programs.md#desktop-shortcuts).

Press Win+S or open Start and type an app name. Try `calc`, `cmd` or
`explorer`. Win+T previews tasks. Press Enter to switch or Esc to cancel.
Right-click a task for window actions. Win+X opens the Start context menu.

Win+E opens Files and Win+I opens Settings. Win+D or the far-right taskbar
strip hides and restores the visible windows. Win+1 and Win+2 target the
first two tasks. Hold Shift as well to request a new instance. Snap Terminal
with Win+Left/Right, maximize with Win+Up and restore or minimize with Win+Down.
If the host takes the Win key, drag the title to a side or the top edge.

Resize **Terminal** from its edges or corners. Double-click its title to maximize
or restore it. Right-click a title bar or press Alt+Space for window commands.
Ctrl with + or - changes just the terminal font. Ctrl+wheel also works over
its contents. Ctrl+0 returns to 16 px. Use the wheel or Page Up/Down to read earlier output. Up/Down recalls commands
and returns to the draft. Drag across output or the edit line and press Ctrl+C
to copy. Right-click or press Shift+F10 for Copy, Paste and Select all.
Run `python tools/scenectl.py smoke --resize --usb`
to exercise these controls.

Run `lspci` in Terminal or on COM1 to inspect the PCI hardware detected at boot.
See [PCI discovery and QMP checks](docs/en/development/pci.md).
Use `.\run.ps1 --usb` for an xHCI keyboard and absolute tablet, or
`.\run.ps1 --usb mouse` for relative motion. The ordinary boot keeps PS/2.
[USB checks](docs/en/development/usb.md) include live removal and reconnection.

To select the physical resolution at boot, use `.\run.ps1 --resolution 1600x900 --usb`.
Other choices are `1024x768` (default), `1366x768` and `1920x1080`.
QEMU uses virtio-gpu 2D automatically at 1366×768 to keep all columns visible.
For VirGL use one of the other three modes. In **Settings** select **Scale**
and choose **125%** or **150%** for larger controls and text rasterized at
the target resolution. **Apply** changes this session and **Save** persists
the choice on the data disk.

Use `.\run.ps1 --virtio-gpu` to run the desktop on a non-VGA
[virtio-gpu 2D display](docs/en/development/virtio-gpu.md). Ordinary boot
keeps the firmware framebuffer. Use `.\run.ps1 --virgl` for off-screen rendering
on a second virtual GPU, including 125% and 150% scaling. It needs a VirGL-capable
QEMU build and a working OpenGL backend. It composites the wallpaper, windows,
desktop controls and pointer. The software compositor remains available on loss.
Press **F6** on VirGL to preview open and minimized windows in perspective.
Click a preview or select it with the arrow keys and press Enter. Esc cancels.

Use `ai ask 'please calculate this' '6*7'` or `ai ask calculator` in Terminal.
[Automation](docs/en/development/automation.md) runs in user space on every boot.
Confirm a launch with Ctrl+Enter or the green button. F10 opens the session log.

For [IPv4 networking](docs/en/development/network.md), boot with
`.\run.ps1 --net` or `.\run.ps1 --net e1000`. In Terminal, use `net info` to
check the lease, gateway and counters. `net resolve example.org` looks up
an IPv4 address. `net connect` and `net serve` exchange TCP streams using
shell pipes or redirection. Ordinary boots leave networking off.

For [HDA playback](docs/en/development/audio.md), start
`.\run.ps1 --audio --wav .\sample.wav` with your own 16-bit PCM file.
Run `play /share/input.wav` in Terminal. Sound is opt-in.

In Terminal or a Files name field, press Ctrl+Shift+U, type `1f680` and
click the preview to insert 🚀. Use `smoke --codepoints` to test mixed-width
text and supplementary file names. Terminal and Files edit whole graphemes.
Type `e`, then Ctrl+Shift+U, `301`, Enter to see `é` while retaining the
original two code points.

To type 你好世界, press F9 in Terminal, type `nihaoshijie`, then press
6 twice. Pick words with 6–8 or click them. Page Up and Page Down show
more words. Use `smoke --phrases` to test input, redirection and renaming.

For Arabic, type `echo ` in US, press F8 three times to select AR, then
type S, B, L for سلام. Press Enter to run it and F8 to switch back to US.
Use `smoke --bidi` to verify mixed directions, selection and file names.

Open **Settings** with F1, Up, Enter. Choose a theme, scale, keyboard layout,
Pinyin mode or pointer speed. Apply changes for the session or press Ctrl+S to
save on the [data disk](docs/en/development/user-programs.md#settings). Closing
with unapplied edits offers Save, Discard or Cancel.

Run `python tools/scenectl.py run --console` for the same shell on COM1.
Without a usable framebuffer SceneOS selects this mode automatically.
Type `help` at the `/ $ ` prompt. Press Ctrl+A then X to quit QEMU.
Use `smoke --console` and `smoke --headless` for interactive serial checks.

The kernel starts through the Limine boot protocol, initializes a serial debug console, reports boot
information, installs its own GDT/TSS/IDT and CR3, manages physical pages with
per-region bitmaps, maps and unmaps 4 KiB pages, provides a reusable
higher-half kernel heap, discovers APIC topology through ACPI MADT, routes a
PIT hardware timer through Local APIC/IOAPIC, selects an HPET monotonic clock
with a calibrated-TSC fallback and CPUID frequency diagnostics, offers an
optional BSP Local APIC scheduler with one-shot idle wakeups, dispatches
hardware lines through a fixed IRQ registry, grows a segmented timer queue
on demand, adjusts input queue capacity under pressure, decodes a PS/2 keyboard
through IRQ1 and a PS/2 mouse through
IRQ12 with Explorer five-button and two-axis scrolling, IntelliMouse and
three-byte compatibility, translates
semantic keys through selectable US, International, German and Arabic layouts into Unicode text
with UTF-8 encoding, and draws a simple framebuffer scene. Initial cooperative
BSP threads add guarded kernel stacks, context switching, exit, and explicit
reaping. Worker records grow in groups of eight up to 32, releasing empty
trailing groups on reap. Worker priorities weight dispatch opportunities
1:2:4 while preserving equal-priority rotation and a bootstrap turn on each pass.
Wait queues support IRQ-driven blocking input, monotonic deadlines
and cancellation. Nested non-preemptible regions reject scheduling while
allowing hardware interrupts. By default the kernel enables PIT-driven worker preemption
before launching init. Test it with `python tools/scenectl.py smoke --thread-preempt --timeout 15`.
On x86-64, each switch selects the incoming thread's privilege-entry stack
in the TSS. The optional [Ring 3 test](docs/en/development/ring3.md) runs
built-in code with user privileges and checks PIT delivery, page permissions
and return to the kernel. Workers can pin
[private address spaces](docs/en/api/paging.md) with isolated lower halves,
shared kernel mappings and checked cross-page copies. Removing the last leaf
reclaims empty dynamic page tables, including shared higher-half branches.
Run `python tools/scenectl.py smoke --address-space --timeout 15` for this path.
Use `python tools/scenectl.py run --lapic-scheduler` for local timer
scheduling with PIT fallback.
[User processes](docs/en/api/process.md) have guarded stacks, timer preemption,
an integer system call ABI, isolated fault exits and parent-owned wait status.
Run `python tools/scenectl.py smoke --process --timeout 15` to exercise these
paths with built-in payloads. Threads preserve x87, MMX and SSE2 state. Add
`--accel whpx` or `--accel kvm` on supported hosts to require hardware SIMD traps.
`--ipc` exercises bounded process mailboxes,
explicit sender permissions, deadlines and peer shutdown.
[Physical allocation](docs/en/api/physical.md), paging and [heap and slab
operations](docs/en/api/heap.md) share a cross-CPU lock and exclude local
preemption. Callers manage object lifetimes. Use `python tools/scenectl.py
run --cpus 4` for a four-CPU QEMU desktop. [AP workers](docs/en/api/kernel-threads.md) copy
large rectangles alongside the BSP. They support local timer preemption, shared
queue scheduling and migration. [User processes](docs/en/api/process.md) can run on every
schedulable CPU. In Terminal use `cpu` to inspect affinity and `cpu 1 calc 1+2`
to run a child on the second CPU. Shared services still run on the BSP.
`smoke --smp` checks CPU identity, interrupt routing, cross-CPU release and TLB invalidation.
Add `--cpus 2 --cpu-slots 8` to exercise six offline MADT slots.
Normal boot enables two-tick preemption and loads [ELF64 programs](docs/en/development/user-programs.md)
from an initramfs. Static programs use local-exec TLS. The [user linker](docs/en/api/runtime-linking.md)
loads PIEs and their versioned libraries, including TLS and RELRO. Try `calc 6*7 | cat`
in Terminal to exercise both `scene-c@1` and `scene-arithmetic@1`. User programs can use
`_Thread_local` and `<errno.h>` alongside the existing negative error returns.
Build an application inside SceneOS with the [native C subset compiler](docs/en/development/native-compiler.md).
In Terminal use `cc /share/primes.c /data/p.spk primes 1`, `pkg install /data/p.spk`
and `pkg run primes 24`. The compiler can also rebuild the shell and six commands from
their original sources in `/share/sdk/src`. Compile C files with `cc -c`, assemble
x86-64 sources with `cc -a` and link the resulting ELF objects with `cc -o` for
packages or `cc -static` for boot archive executables. Use `--source FILE` to supply
your own source. `smoke --toolchain` compares compiler generations, verifies guest
and LLVM links and reboots with a guest-built shell, compiler and static libc.
The second boot uses all seven guest-assembled kernel objects after checking
the entry and all four load segments. SceneOS compiles the original boot range
checks, memory operations, UTF-8 codec, boot graphics, ACPI lookup,
HPET clock, MADT routing, IRQ registry, keyboard state, PS/2 controller,
keyboard and mouse drivers, COM1, PIT, log, console, TSC, monotonic clock, local timer,
timer queue, memory guard, physical page allocator, x86-64 page tables, slab allocator, heap, input queue, text translation,
archive index, ELF loader, private regions, SMP startup, parallel dispatch, thread scheduling,
context initialization, exception and interrupt dispatch, GDT and TSS setup, APIC control, PCI configuration and enumeration, device resource management, the block service, ATA, the virtio PCI transport, virtio-blk, AHCI, virtio-rng, virtio-net, e1000, the NIC service, HDA driver and mixer, xHCI, USB input service, HID decoder, keyboard layouts, display service, virtio-gpu, VirGL, FAT names, journal, FAT32, VFS, processes, IPC, requests, system calls, program launch, kernel entry and the Limine adapter.
The guest links the ordinary kernel from all 72 C and seven assembly objects in
`/share/sdk/kernel.rsp`. Tests compare the three request sections with Clang and the final kernel with LLD.
The guest also builds 23 static programs including `init`, file commands,
`play`, Counter, `net` and `netd`. The rebuilt `mkinit` installs them using a
[replacement map](docs/en/development/user-programs.md). Five test builds of
`init` and a network test build of `netd` match their CMake configurations.
Thirty-eight boots with LLD-linked test kernels check physical allocation, private roots, heap, timers,
thread growth, preemption, register isolation, exception stacks, guard faults, PIC fallback, LAPIC recovery, PCI enumeration, MSI-X, disk queues with interrupt and polling recovery, isolated Ethernet, entropy, HDA mixing, xHCI polling and hotplug, 2D GPU reset, SMP, archives, ELF and input. Only address space and
program tests use guest-built paging objects with fault injection. Only the SMP
test uses a thread object instrumented for wakeups during a stack switch.
The IST4 breakpoint, forced PIC, PCI, block and audio tests use separate guest-built variants.
The guest builds 17 entry variants from the same source and checks the scheduler
and test selection against CMake before linking.
Two boots use a guest-built VFS variant to interrupt and recover a FAT32 transaction.
A third uses a separate VFS variant to verify concurrent pipes and shell redirection.
Two mailbox boots check all eight CPUs, then PIC without HPET. Two more verify
package installation and rollback across an interrupted version switch.
Seven more boots test COM1 with and without HPET, TCP loopback with virtio-net
and e1000, the PS/2 desktop, USB input and virtio-gpu recovery. Add `--toolchain-virgl`
to `--toolchain` on an OpenGL host to test eight window previews during GPU reset and
firmware fallback after renderer loss.
Start with `python tools/scenectl.py run --kernel-sdk` and a clean data disk.
In Terminal, build the kernel and programs, then pack the runtime archive.

```text
sh -e < /share/sdk/kernel.sh
sh -e < /share/sdk/user.sh
mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map
```

These commands leave the active boot media untouched. The remaining programs
and the initial boot media still use the host build.

Try the [package manager](docs/en/development/packages.md) with
`pkg install /share/units2.spk` and `pkg run units 68 f c` for 20.
Use `pkg versions units` to inspect releases. A single `pkg rollback units`
returns to the previous selection if one exists.
The bootstrap thread drives interruptible idle and bounded
timer dispatch. The user process `/bin/init` spawns `/bin/echo` and waits for
it, then runs the [user-space desktop](docs/en/api/desktop.md).
Screen and window buffers use guarded private mappings. `scene_map` and
`scene_unmap` also let other processes request and release [anonymous memory](docs/en/api/process.md).
The terminal connects the shell's standard streams to pipes. Boot diagnostics
still go to serial. Press F8 or click the taskbar layout button to cycle US, INTL, DE and AR.
The terminal edits Unicode scalars and sends UTF-8. Try apostrophe then E in
INTL for é, or right Alt plus E in DE for €. For Chinese, type `echo ` with
a trailing space, press F9, type `nihao`, press Space twice, then Enter.
F9 returns to your previous layout. The [offline input method](docs/en/development/input-and-ps2.md)
uses [redistributed font and dictionary data](THIRD_PARTY.md).
The [block layer](docs/en/api/storage.md) supports ATA PIO, modern virtio-blk
and SATA AHCI. Use `.\run.ps1 --virtio-disk` or `.\run.ps1 --ahci-disk`
to attach the project disk via PCI. The default is ATA.
See [driver checks](docs/en/development/pci.md).
Run `python tools/scenectl.py smoke --block --timeout 15` for isolated disk I/O.
QEMU runs keep a project-local 64 MiB FAT32 disk at `build/<preset>/data.raw`,
mounted at `/data`. Back it up before removing the build directory. The
`--files` smoke test uses a separate image and boots twice to check persistence.
It interrupts a journal update between boots and verifies both FATs and allocation.
Use `cp /bin/echo /data/echo` and `mv /data/echo /data/sample` to try a binary copy
and rename. Both commands protect existing destinations.
Use `echo test > "/data/你好 notes.txt"` and `ls /data` to try Unicode filenames.
The terminal accepts Pinyin via F9. See [user programs](docs/en/development/user-programs.md).
Try `mkdir /data/work` and `ls -p /data`. Use `rm` for files and `rmdir` for
empty directories. Open files and active working directories are protected.
User utilities include `sh`, `echo`, `cat`, `ls`, `pwd`, `wc`, `upper`, `sleep` and `calc`.
Try `calc (1.5+2)*3` in Terminal for a double-precision result of `10.5`.
Run `sleep 0.5` in Terminal to wait half a second while Counter remains active.
Run `abi` in Terminal to see the x86-64 interface version and `abi 51` to
check a call number. Use `--shell` for [ABI and legacy checks](docs/en/project/compatibility-policy.md),
pipelines, redirection and the prompt through pipes.

## Quick start

Requirements: Python 3.10+, CMake, Ninja, Clang/LLD, NASM, and QEMU.
ISO production uses xorriso on Linux/macOS or in CI. QEMU on Windows boots
directly from project files without an ISO tool.

On Windows:

```powershell
.\bootstrap.ps1
.\build.ps1
.\run.ps1
```

On Linux:

```sh
./bootstrap.sh
./build.sh
./run.sh
```

`bootstrap` downloads only the pinned Limine binary package into
`.scene-sdk/`. It does not require administrator privileges and does not
modify the registry, global `PATH`, shell profiles, or system directories.
Run `python tools/scenectl.py doctor` to see missing host tools before
building.

For a repeatable screen check, run `python tools/scenectl.py smoke --desktop`.
It boots the ordinary image, injects PS/2 input and verifies screen pixels and
child exits. With PNG support, QEMU saves the clicked view in
`build/dev/desktop-clicked.png`. Run `python tools/scenectl.py smoke --windows`
to check Start, arithmetic, separate instances and reopening after all eight
windows close. Use `python tools/scenectl.py smoke --file-manager` to check
file operations and verify both FAT copies. Run `python tools/scenectl.py smoke --clipboard`
for text selection, cross-window paste and long Unicode paths. Use `--drag-drop`
for file transfer review and paths dropped on Terminal. Use `--settings` for
scaled interaction, persistence and conflict handling. These tests use disposable disks.

Documentation is available in [Chinese](docs/zh/README.md) and
[English](docs/en/README.md).

## Current scope

- Architecture: x86-64 only
- Language: C17 and NASM
- Kernel model: modular monolithic, with isolation-friendly interfaces
- Build: CMake presets with Ninja
- Emulator: QEMU by default; Bochs is optional
- Boot: pinned Limine protocol and binary release
- License: MIT

SceneOS is a clean implementation. NNOS is used as a historical and behavioral
reference, not as the source tree of the new kernel.

See [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY.md).
