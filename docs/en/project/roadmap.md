# Implementation roadmap

This roadmap defines order, not dates. Every milestone requires automated,
observable completion criteria.

**M5.5 desktop usability** takes priority from baseline `2946cd9`. Keep the
existing native builds and regression tests. Further self-hosting work is on
hold. Outstanding M6 and longer-term work remains on this roadmap.

## M0: reproducible bootstrap (complete)

- C17 and NASM x86-64 freestanding project.
- CMake Presets and Ninja.
- Pinned Limine BIOS/UEFI boot image.
- Serial logging, panic, boot information, and memory-map summary.
- Framebuffer boot scene with a headless fallback.
- Windows/Linux wrappers, tool diagnosis, and project-local bootstrap.
- QEMU UEFI virtual-FAT smoke test; Windows can run without an ISO tool.

## M1: exceptions and memory (initial version complete)

- GDT, IDT, exception entry, and register frames. (initial version complete)
- Per-region bitmap physical allocation, release, and reuse. (initial version
  complete)
- SceneOS-owned CR3, four-level map/unmap, and higher-half heap. (initial
  version complete)
- Page-fault diagnostics, address translation, and multi-page heap tests.
  (initial version complete)
- TSS, Ring 0 stack, and critical-exception IST stacks. (initial version
  complete)
- Splitting, coalescing, releasing, and reusable kernel heap. (initial version
  complete)
- Preemption exclusion for BSP physical allocation, mapping and heap operations.
  (initial version complete)
- Reclaim dynamic intermediate tables and revoke shared links from all
  private roots. (initial BSP version complete)
- Boot and runtime physical reservations, aligned contiguous allocation, exact release,
  exhaustion and recovery. (initial BSP version complete)
- Heap growth rollback, tail reclamation and capacity checks. (initial BSP version complete)
- Single-page slabs for process and open file records, including empty-page
  reclamation. (initial BSP version complete)
- Concurrent heap, physical and slab allocation on 2–8 CPUs, cross-CPU release
  and shared mapping invalidation. (initial xAPIC version complete)

## M2: time, interrupts, and input (in progress)

- PIC-compatible bootstrap, ACPI MADT discovery, and Local APIC/IOAPIC
  migration. (initial version complete)
- PIT 100 Hz hardware ticks with an interrupt watchdog. (initial version
  complete)
- Shared ACPI table lookup, HPET as the preferred clock, a PIT-calibrated TSC
  fallback, nanosecond conversion, and a boot-time timer queue. (initial
  version complete)
- Fixed legacy-IRQ registration, MADT-override routing, attach/detach, and PIT
  driver migration. (initial version complete)
- PS/2 Set 1 keyboard input and a unified semantic key-event queue. (initial
  version complete)
- Pause, Print Screen, keypad and runtime LED acknowledgements. (initial QEMU version complete)
- PS/2 three-byte mouse packets and relative pointer events. (initial version
  complete)
- CPUID/TSC frequency cross-checking, diagnostics, and boundary self-tests.
  (initial version complete)
- BSP Local APIC timer calibration against HPET/PIT, one-shot/periodic delivery,
  stop and pending-interrupt drain, plus PIC compatibility regression.
  (initial optional evaluation complete; PIT remains the default)
- Optional BSP local timer preemption, one-shot deadline wakeup and PIT
  fallback on counter stall. (initial version complete)
- Dynamic timer growth, stable cancellation, rollback, reclamation and bounded
  dispatch under preemption. (initial version complete)
- Power-state validation. ARAT diagnostics and
  injected counter stops are covered. Hardware deep C-state and frequency
  transition testing is still pending.
- Minimal US keyboard layout, Shift/Caps rules, derived Unicode text events,
  and UTF-8 encoding. (initial version complete, on the input consumer side)
- IntelliMouse wheel negotiation, three/four-byte packets, nine-bit motion
  correction, and APIC/PIC input acceptance. (initial version complete)
- Input FIFO growth under pressure, partial rollback, overflow accounting and
  idle reclamation. (initial BSP version complete)
- Explorer five-button and two-axis scrolling, desktop routing and Counter
  screen checks. (initial version complete)
- US, INTL, DE and AR switching, AltGr, Latin dead keys and UTF-8 terminal
  round trips. (initial version complete)
- Offline Pinyin, keyboard and mouse selection and multi-character commits. (initial version complete)
- BSP kernel input subscriptions, filtering, slow reader isolation and wakeups. (initial version complete)

## M3: threads, processes, and user space (initial BSP version complete)

- Cooperative BSP threads, software context switching, guarded stacks, exit,
  explicit reaping, and register/stack/lifecycle/guard-page QEMU acceptance.
  (initial version complete)
- Atomic condition check/enqueue, FIFO single/batch wakeup, blocking input
  consumers, and real IRQ wakeup. (initial version complete)
- Monotonic deadlines, wait cancellation by thread ID, and timed blocking
  input. (initial version complete)
- Worker sleep, exclusive join, process ownership and user sleep. (initial version complete)
- Per-thread x87, MMX, SSE2, preemption, hardware traps and user calc. (initial BSP version complete)
- Interruptible bootstrap idle and bounded timer dispatch. (initial version complete)
- Nested per-thread non-preemptible regions and scheduling checks. (initial version complete)
- Optional PIT worker preemption, deferred switching at outermost leave,
  and input under CPU load. (initial version complete)
- Three weighted priority levels with progress for bootstrap and low-priority
  workers. (initial version complete)
- On-demand worker capacity from 8 to 32 slots, empty tail group reclamation
  and allocation failure rollback. (initial version complete)
- BSP preemption audit of IRQs, input, logging, memory, timers and process
  lifetimes. (initial version complete)
- Per-thread x86-64 TSS RSP0 switching and bootstrap restoration. (initial version complete)
- Built-in Ring 3 execution, PIT return and four controlled page faults.
  (initial focused validation complete)
- Private lower halves, shared kernel mappings, root switching, cross-page
  copying and private table reclamation. (initial version complete)
- Single-threaded processes, user preemption, exit, wait, fault isolation and
  initial system calls. (initial version complete)
- Bounded IPC mailboxes, sender grants, deadlines and peer exit. (initial version complete)
- Static ELF64 programs, read-only initramfs, a small libc and user child
  processes on ordinary boot. (initial version complete)
- Static TLS, FS/GS state, thread-local errno, rollback and guard pages. (initial version complete)

## M4: storage and Unix command line (initial version complete)

- Synchronous block layer and ATA PIO validation driver. (initial version complete,
  virtio and AHCI in M6)
- VFS, FAT32 read/write, file descriptors and native paths. (initial version complete)
- FAT32 subdirectories, deletion, metadata, busy references, reboot and
  on-disk verification. (initial short-name version complete)
- Rename, subtree moves, exclusive staging and user-space cp and mv.
  (initial short-name version complete)
- Sector rollback, mount recovery and resumable release on the project disk.
  (initial QEMU version complete, physical power loss unverified)
- VFAT names, Unicode paths, short aliases, recovery across directory clusters
  and Chinese input in the desktop. (initial version complete)
- Interactive COM1 rescue shell, boot option and fallback without VGA or PS/2.
  (initial QEMU version complete)
- User shell, pipelines, redirection and basic Unix tools. (initial version
  complete, on-screen terminal in M5)

## M5: first-class desktop (initial version complete)

- User-space window server, 32-bit ARGB compositor and window protocol.
  (initial version complete)
- On-demand guarded private memory for screen and window buffers. (initial version complete)
- Taskbar, terminal, counter, focus, dragging, minimize, close and relaunch.
  (initial version complete)
- Ordinary-boot keyboard, mouse, screen and process-reaping checks. (`smoke --desktop`)
- BMP and supplementary bitmaps, offline Pinyin and Unicode code point input. (initial version complete, `smoke --codepoints`, `--desktop`)
- Unicode 16 extended grapheme editing and NFC display. (initial version complete, `--programs`, `--files`, `--codepoints`)
- Offline Pinyin phrases, explicit boundaries, mixed selection and word undo. (initial version complete, `--programs`, `--phrases`)
- Unicode 16 single-line bidirectional ordering, Arabic keyboard and contextual shaping, mixed direction editing. (initial fixed-cell version complete, `--programs`, `--bidi`, `--text-input`)
- General registration, Start, multiple instances, Calculator and input loss
  recovery. (initial checks in `smoke --windows`, `--programs` and `--thread-wait`)
- Mount revisions, guarded paths and tracked staging protect replacements
  during selection and copy.
  (initial version complete, `smoke --files`)
- Files navigation, text and hex previews, creation, rename, file copy,
  move, deletion and conflict checks. (initial version complete, `smoke --file-manager`)
- Session text clipboard, Terminal selection, cross-window paste and long Unicode paths. (initial version complete, `smoke --clipboard` and `--programs`)
- File drops, cross-window copy and move review, quoted terminal arguments and file clipboard. (initial version complete, `smoke --drag-drop`)
- Settings, logical DPI scaling that fits the display, day/night themes, input preferences and persistence. (initial version complete, `smoke --settings`)

## M5.5: everyday desktop usability (in progress)

Exercise the ordinary QEMU boot with both GUI and CLI as first-class interfaces.
Follow familiar Windows interactions. Daily tasks must work with software display
and may benefit from acceleration.

- P0 text and display. Use clear greyscale glyphs and shared size metrics for
  mixed Chinese, Latin and numbers. Align IME, selection, caret and wrapping.
  Keep 1024×768 and exercise 1366×768, 1600×900 and 1920×1080. Test physical
  resolution and UI scaling independently, with layout, drawing, clipping
  and pointer hit tests at the target DPI.
  - Implemented 22,348 outlines, greyscale coverage, caching and bitmap fallback.
    Exercise with `--desktop`, `--phrases` and `--codepoints`.
  - Terminal uses shared metrics for 14–28 logical pixel sizes, independent
    of desktop scaling. Use `--display-mode` and `--bidi` for mixed text,
    wrapping, bidirectional selection and caret positions. Other controls
    still need their own sizing policies.
  - Verified native drawing, mixed text, clicks and edge clipping in QEMU at
    100%, 125% and 150% for all four physical sizes.
    Run `smoke --display-mode --resolution 1600x900` to check a mode.
- P0 windows and input. Use Alt+Tab in recency order and Tab within controls.
  Test system shortcuts, taskbar activation and minimization, caption buttons,
  double-click maximize and restore, and edge resizing. Verify hover, press,
  cancel on release outside, keyboard focus, occlusion and application exit.
  - Implemented Alt+Tab, F7, Ctrl+Esc, taskbar activation and minimization,
    caption press and cancel, and Tab navigation in Calculator and Settings.
    Check with `--windows`.
  - `--windows` also covers both Win keys, Show Desktop, numbered task keys,
    Start and task capture with release outside, Win+E for Files, Win+I for
    Settings and Win+Space for keyboard layouts.
  - `--resize` covers Terminal keyboard and pointer snapping, corner drags, maximize and restore, title double-click,
    right-click and Alt+Space menus, keyboard move and size. Clients opt in.
    The other four applications retain fixed dimensions.
- P1 workflows. Adapt terminal rows and columns to the window. Add scrollback,
  command history, mouse selection and clipboard operations. Share widgets and
  keyboard navigation across desktop icons, context menus, Start, taskbar,
  Files and Settings. Exercise creation, copy, move, rename, deletion
  confirmation and persistence across reboot.
  - Terminal reflows graphemes, retains hard breaks and supports wheel and page
    scrolling, 32 history entries and draft restoration. Mouse selection and context
    menus work in the edit and scrollback. Verify with `--clipboard` and `--bidi`.
  - Counter, Calculator and Settings use shared button drawing, hit testing,
    capture, release cancellation and keyboard navigation. Verify with
    `--windows` and `--settings`. Files uses the same buttons in its
    sidebar, toolbar and dialogs.
  - `--file-manager` exercises double-clicks, Alt navigation, mouse side buttons,
    focus, release cancellation and stale history. Ctrl+C copies paths from
    the list. Paste into a folder still requires review. Check `--clipboard`
    and `--drag-drop` too. Address and name fields share grapheme selection, mouse positioning
    and clipboard handling. Ctrl+L and Alt+D focus the path. F2 preserves file
    extensions.
  - File rows, list background and edit fields now have right-click and
    keyboard menus. Verify disabled read-only commands, explicit deletion and
    transfer review with `--file-manager`.
  - `--shortcuts` verifies desktop launches, grid moves, keyboard selection, context
    menus, DPI reflow, persistence and conflicts across boots.
  - `--launcher` verifies Start search, Win+X, Win+T, hover previews, background
    window actions, middle-click launches and high DPI.
  - Files supports continuous scrolling, thumb dragging and directory-wide
    Home and End. `--file-manager` verifies independent selection, off-screen
    menus, cancellation, read-only controls and stale scroll rejection.
  - Settings merges layout changes and prompts before losing unapplied edits.
    `--settings` covers Ctrl+S, keyboard and pointer confirmation, taskbar
    close from minimized state, disk conflicts and reboot.
- P2 appearance and applications. Unify icons, hierarchy, light and dark colours,
  spacing and motion. Reopen files saved in the text editor, observe live
  processes and resource changes in the system monitor, and open, zoom and
  switch images in the viewer. Exercise invalid inputs and recovery.

Retain existing regressions at every stage. Add keyboard and pointer automation,
screenshot review and relevant performance and compatibility checks. Update CI,
bilingual development and API docs, and the handoff. Fix kernel issues that
affect usability. Additional native builds and media creation can wait.

## M6 and beyond

- ACPI spans and MCFG validation, PCI boot inventory, ECAM and CF8/CFC, read-only `lspci`. (initial version complete, [acceptance](../development/pci.md))
- Exclusive PCI ownership, MMIO, coherent DMA, single-vector MSI-X and teardown. (initial version complete, `--pci`, `--block --virtio-disk`)
- Modern virtio-blk data disk, flush, I/O errors, journal recovery and desktop operations. (initial version complete, [acceptance](../development/pci.md))
- MADT CPU matching, offline slots and multi-IOAPIC routing. ([initial tests](../development/interrupts-and-time.md), dual-controller delivery pending)
- Further ACPI support, hotplug, IOMMU and additional drivers.
- [Cross-CPU monotonic time](../development/interrupts-and-time.md) and TSC startup correction. (initial version complete, long-term drift pending)
- SMP [kernel dispatch, preemption, migration and load balancing](../development/kernel-threads.md). (initial AP version complete)
- Mixed BSP/AP wait queues, remote wake and cancellation, sleep and deadlines. (initial version complete, `--smp`)
- [Preempted user migration, inherited affinity and remote fault collection](../development/kernel-threads.md).
  (Initial version complete, `--process --cpus 4` and `--shell --cpus 2`)
- Cross-CPU mailboxes, grant revocation, eight competing senders and exit cleanup. (Initial version complete, `--ipc --cpus 8`)
- [Cross-CPU service requests, authorization, deadlines and cleanup](../api/process.md). (Initial version complete, `--shell --cpus 8`)
- Cross-CPU pipes and shared archive offsets. (Initial version complete, `--shell --cpus 8`)
- [Cross-CPU block requests and shared FAT32 files](../api/storage.md). (Initial version complete, `--block --slow-disk`, `--files --cpus 8`)
- FAT32 sequential transfers reuse validated cluster positions with mirror checks and transaction rollback. (`--block`, `--toolchain`)
- Continue shared service concurrency audits. Process lifecycle, paths and controller commands remain on the BSP.
- [USB xHCI, HID, absolute input and root hotplug](../development/usb.md). (Initial QEMU version complete)
- [PCI MSI, HDA output, process mixing, file and pipe playback](../development/audio.md). (Initial QEMU version complete)
- [SATA AHCI data disk, DMA transfers, flush, recovery and FAT32](../development/pci.md). (Initial QEMU version complete)
- Extend USB devices, hubs, audio routing and storage controllers as needed.
- [virtio-net, e1000, DHCPv4, ARP, ICMP and UDP](../development/network.md). (Initial QEMU version complete, `--network`)
- [virtio-rng, DNS A records and alias following](../api/network.md). (Initial UDP version complete, `--network`)
- [TCP, DNS truncation fallback and shell streams](../development/network.md). (Initial version complete, `--network`, `--headless --net`, hardware and long-run checks pending)
- [User-space aid, structured actions, desktop consent and session audit](../development/automation.md). (Initial gateway complete, `--shell`, `--automation`)
- [Offline intent model, restricted responder and refusal checks](../development/automation.md). (Initial version complete, broader coverage, permissions and audit extensions pending)
- [Dynamic linking](../api/runtime-linking.md) loads archive PIEs with startup TLS,
  versioned SONAMEs and RELRO. Check calc pipelines, transitive dependencies,
  constructors, finalizers, fault isolation and missing libraries.
- [Packages, side-by-side runtimes, installation, selection and rollback](../development/packages.md).
  Initial single-user version. `--packages` checks interruption recovery and two
  incompatible ABIs. Publisher verification and a management UI remain.
- [Stable ABI and continuous legacy compatibility](compatibility-policy.md). x86-64 discovery and frozen fixtures in place. Stable release and wider app and data coverage remain.
- Read-only archive subdirectories, public headers and command sources. Host and guest support 512 regular files and 256 implicit directories. Tests cover full-capacity repacking and overflow rollback. (Initial version complete, `--programs`, `--toolchain`, `--files`, `--file-manager`)
- [Self-hosting toolchain](../development/native-compiler.md). C subset compiler rebuilds itself from its source tree and builds 23 static programs from SDK sources in the guest, including `init`, the compiler, the shell, file commands, the audio player, Counter, the network client and its daemon. ELF objects, cross-file linking and LLD interoperability are covered by `--toolchain`. The guest assembler covers both runtime variants and all seven normal kernel assembly objects. The guest compiler builds the boot range checks, common memory operations, UTF-8 codec, boot graphics, ACPI table lookup, HPET clock, MADT routing, IRQ registry, key state, PS/2 controller and input drivers, serial port, PIT, log, console, TSC, monotonic clock, local timer, timer queue, memory guard, physical page allocator, x86-64 page tables, slab allocator, kernel heap, input queue, text translation, boot archive index, ELF loader, private memory regions, SMP startup, parallel dispatch, thread scheduling, context initialization, exception and interrupt dispatch, GDT and TSS setup, APIC control, PCI configuration and enumeration, device resource management, the block service, ATA, the virtio PCI transport, virtio-blk, AHCI, virtio-rng, virtio-net, e1000, the NIC service, HDA driver and mixer, xHCI, USB input service, HID decoder, keyboard layouts, display service, virtio-gpu, VirGL, FAT names, journal, FAT32, VFS, processes, IPC, requests, system calls, program launch, kernel entry and the Limine adapter from source. An ordered response file directs the guest linker to build the ordinary kernel from all 72 guest C objects and seven guest assembly objects. The rebuilt `mkinit` uses a map to install the 23 static programs in a newc archive. Network, audio, file, shell and package tests use separate guest-built `init` variants. Only network tests use a guest-built `netd` with a test shutdown request. Kernel tests exercise reservations, contiguous allocation, recovery after physical memory exhaustion, private page table rollback, remote TLB invalidation, slab reclamation, timer growth, thread reclamation, weighted preemption, remote wakeups, migration, register isolation after preemption, exception stacks, fault addresses, PIC fallback, offline CPU detection, local timer and MSI-X recovery, PCI configuration ports, block queues and cancellation across three disks, interrupt and polling recovery for virtio-blk and AHCI, two network drivers, short entropy reads, DMA release, mixed audio with MSI and polling, HID and keyboard tables, USB hotplug and polling, 2D scanout recovery, FAT32 journal recovery, concurrent pipes, eight-CPU mailbox traffic, package recovery, archive rollback, ELF and TLS loading, anonymous page isolation and input wakeups with guest-built objects. After host comparisons, both guest outputs boot together for TSC fallback without HPET, HPET, COM1, TCP loopback on both NICs, separate PS/2 and USB desktops and virtio-gpu. Optional `--toolchain-virgl` checks window projection, depth, reset and renderer loss. Static ELF and zero-initialized TLS allow a second build of the static compiler, shell and archive utility after reboot. Both generations match byte for byte. Full assembly, other system tools and full media rebuilds remain.
- [virtio-gpu 2D display](../development/virtio-gpu.md) supports partial updates, full restoration after reset and serial fallback. The desktop uses software composition and QEMU's 2D backend.
- [VirGL](../development/virtio-gpu.md) renders desktop damage at 100%, 125% and 150% on a second virtual GPU. It reads back into VGA and supports recovery without losing input.
- VirGL alpha composition covers the wallpaper, eight windows, desktop controls and pointer. Test overlap, recovery and reaping with `--virgl --windows`.
- The F6 window switcher uses perspective projection, depth testing and picking for upright windows. Check overlap, minimized clients and renderer interruptions with `--virgl --windows`.
- Remaining graphics work includes free viewpoints, stereo and tracking, direct accelerated scanout, hardware validation and VR Shell.
