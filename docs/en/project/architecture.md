# System architecture

SceneOS currently runs on x86-64. A modular monolithic kernel manages processes,
memory, filesystems and devices. The user process `/bin/desktop` combines the
desktop shell, window server and compositor. GUI clients run in separate
processes. Use the [source index](../development/repository-layout.md) to find a feature.

## Layers

The diagram groups responsibilities and includes possible future service moves.
See [From boot to desktop](#from-boot-to-desktop) for current process boundaries.

```text
Applications and desktop
  ├─ Windows-style desktop shell, file manager, and settings
  ├─ Unix-style terminal and command-line tools
  └─ Applications

User-space system services
  ├─ init and service management
  ├─ window server and compositor
  ├─ aid and the JSON operation gateway
  └─ migratable network and storage services

System ABI
  ├─ ELF64 loading
  ├─ system calls
  ├─ IPC, handles, permissions, and auditing
  └─ libc and the Scene SDK

Modular monolithic kernel
  ├─ scheduling, processes, and threads
  ├─ physical memory, page tables, and virtual memory
  ├─ VFS, block devices, and core drivers
  └─ interrupts, timers, PCI, and ACPI

Architecture and platform
  └─ arch/x86_64, with arch/aarch64 possible later
```

## From boot to desktop

1. [Limine configuration](../../../boot/limine.conf) specifies the kernel and
   `initramfs.cpio`. The [linker script](../../../kernel/linker/x86_64.ld) selects
   [kmain](../../../kernel/src/main.c) as the entry. It calls
   [scene_boot_collect](../../../kernel/src/boot/limine_boot.c) for memory, CPU,
   framebuffer and boot module information before bringing up memory management,
   interrupts, clocks, scheduling and devices.
2. [scene_program_boot](../../../kernel/src/core/program.c) mounts the
   [read-only boot archive](../../../kernel/src/core/initramfs.c), initializes
   the [VFS](../../../kernel/src/fs/vfs.c) and launches `init` and `aid`.
   It also starts `netd` when networking is enabled and the NIC service is ready.
3. [init](../../../user/programs/init.c) runs and reaps `echo`, then selects
   the desktop or serial console. On ordinary boots,
   [desktop](../../../user/programs/desktop.c) loads preferences, starts Terminal
   and Counter, and focuses Terminal. [Terminal](../../../user/programs/terminal.c)
   connects two pipes to a separate [shell](../../../user/programs/sh.c).

Indentation shows which process launches each child. The tree omits processes
that have exited. Program names refer to executables under `/bin`.

```text
Kernel
├─ init
│  └─ desktop
│     ├─ terminal
│     │  └─ sh
│     │     └─ external commands such as ls
│     ├─ counter
│     └─ on demand, e.g. browse / calculator / settings
├─ aid
│  └─ intent (when the local classifier starts successfully)
└─ netd (when networking is enabled)
```

## How input reaches the screen

Follow **Win+E opening Files** through the system.

1. PS/2 or USB drivers publish to the [kernel input queue](../../../kernel/src/core/input.c).
   The desktop reads `INPUT_RAW` through the [display and input interface](../../../kernel/src/graphics/display.c).
2. `keyboard()` in [desktop.c](../../../user/programs/desktop.c) recognizes the key
   combination. [launcher_super](../../../user/desktop/launcher.c) handles Win+E.
   [windows.c](../../../user/desktop/windows.c) looks up `APP_FILES` in the
   catalog and launches `/bin/browse`.
3. [Files](../../../user/programs/browse.c) registers through the
   [window protocol](../../../user/include/window.h), reads directories through
   the VFS and sends drawing commands followed by `WINDOW_COMMIT`. Process
   mailboxes carry [window messages](../api/desktop.md). The client manages directory contents.
4. The desktop processes messages in `receive()`, publishes client updates
   in `commit()` and selects a composition path in `compose()`. The
   [output module](../../../user/desktop/output.c) handles scaling and presentation.
   Supported devices can also use [layer composition](../../../user/desktop/layers.c)
   with [VirGL](../development/virtio-gpu.md). The desktop draws the pointer.

## GUI and headless operation

The kernel does not depend on a GUI. SceneOS defines two supported boot forms:

- `desktop`: the default product mode, starting the compositor, desktop shell,
  and system applications.
- `console`: recovery, debugging, server, and display-less operation.

The desktop, command line, and kernel each have independent milestones and
release gates. Headless support does not permit the GUI to become indefinitely
optional work.

## Architecture boundary

Core code must not directly use CR3, port I/O, APIC registers, or x86 page table
formats. `arch/<architecture>` owns interrupt control, CPU-local state, page
tables and TLB operations, context switching, atomics and barriers, and
architecture timers. These interfaces are selected at compile time and do not
require runtime virtual dispatch.

## Monolithic to hybrid evolution

Initial modules use function calls. Interfaces should still define request
objects, error reporting, lifecycle, ownership, timeout, and cancellation
semantics without exposing arbitrary internal pointers. Selected modules may
later move behind IPC. SceneOS does not promise an effortless conversion to a
pure microkernel; isolation boundaries will follow reliability and performance
evidence.

## Current implementation status

### Memory and address spaces

M1 now installs a SceneOS-owned x86-64 GDT, TSS, and exception IDT. Double
fault, NMI, and machine check use independent IST stacks; a diagnostic
exception can also verify a real stack switch through a dedicated IST stack.
The boot adapter
converts the Limine memory map into architecture-neutral usable physical
regions; the core memory module provides early 4 KiB page allocation while
reserving the first 1 MiB. Per-region state bitmaps support boot and runtime
reservations, physically aligned runs and exact release. The paging module clones Limine's active four-level
structures and switches to a SceneOS-owned CR3; it supports 4 KiB mapping,
unmapping, and physical-page return. The kernel heap starts at
`0xffffc00000000000`, commits physical pages on demand, and supports block
splitting, adjacent-free-block coalescing, freeing, and reuse. Individual BSP
physical allocation, mapping and heap operations exclude preemption.
The last unmap reclaims dynamic intermediate tables and synchronizes shared
top-level entries in all private roots. Failed heap growth rolls back new
mappings. Freeing the tail returns whole pages above a four-page minimum.
Process records and regular open files have separate slab caches. Pipes with
4 KiB buffers remain on the heap. A nested ticket lock serializes memory
operations across processors. Removing shared mappings waits for remote
invalidation before releasing tables. [APs](../api/cpu.md) also help copy
large rectangles to the framebuffer.
### Interrupts, clocks and input

M2 now performs 8259A-compatible initialization, discovers the Local APIC,
IOAPIC, and IRQ overrides from ACPI MADT, and routes the 100 Hz PIT IRQ to the
BSP Local APIC on the default Q35 path. A shared ACPI lookup layer validates
RSDP, XSDT/RSDT, and target tables. The core time layer prefers the 64-bit HPET
main counter and falls back to a PIT-calibrated TSC, exposing either as
nanosecond monotonic time. Both clock paths record the PIT-measured TSC
frequency, CPUID.15H frequency, and invariant flag, comparing frequencies with
a 5% tolerance. CPUID data is diagnostic only and does not override source
selection or the measured frequency. A min-heap timer queue grows from a
32-entry boot reserve on demand. It supports
scheduling, cancellation, and due-callback dispatch outside IRQ context.
The core IRQ layer now owns a fixed 16-entry legacy-line registry. The x86
layer routes each attached line through its MADT override to the IOAPIC; PIT
also attaches IRQ0 through this interface instead of being hard-coded in the
interrupt dispatcher. An optional BSP Local APIC timer uses dedicated vector
48, calibrates against HPET or PIT, and supports one-shot/periodic delivery,
stop, and pending-interrupt drain without consuming legacy IRQ slots. Normal
boot still uses PIT. PIC fallback disables any firmware-enabled Local APIC to
restore direct 8259A delivery. Optional local scheduling uses periodic slices
and one-shot idle deadlines. PIT takes over on counter stall. CPUs share the main HPET
counter when available. For the TSC fallback, the [clock core](../../../kernel/src/core/clock.c)
measures per-CPU offsets during startup and corrects readings. Hardware
power-state validation and shared IRQ handlers remain pending.

The input core provides a device-independent FIFO. Bootstrap grows it from 64 to
at most 4,096 events under pressure and reclaims it after idle. IRQs only use
prepared slots. The initial i8042
driver configures PS/2 translation, consumes Set 1 bytes on IRQ1, tracks key
state and modifiers, and publishes press/release/repeat events. Special
prefixes span interrupts. Bootstrap issues lock LED bytes and IRQ1 reads ACKs.
INPUT_RAW delivers key positions only to the authorized desktop. INPUT retains
US translation. Key maps and UTF-8 codecs are shared across kernel and user space.
The desktop manages US, INTL, DE and AR layouts, AltGr and dead keys. Focus changes
cancel pending accents. Terminal edits extended graphemes and sends UTF-8 through pipes.
The desktop loads read-only bitmaps and a Pinyin index. Composition stays with
the current focus and commits in one message to clients opting into text.
Terminal, Files and the compositor share widths. Clients resolve each visible
row before sending packets. They place mixed directions, selection and Arabic
forms by visual column and preserve logical order in files and pipes.
A shared i8042 controller layer also
enables the second port. The mouse probes IntelliMouse and Explorer during boot.
IRQ12 reads three or four bytes per packet according to the ID and publishes
nine-bit motion, five-button changes and both scroll axes. The desktop routes
these to the client under the pointer. Protocol decoding has independent tests.
Command polling requires IF clear at boot. The BSP publishes the same event ID
to the primary queue and up to eight filtered kernel subscriptions. Slow readers
drop copies independently. A dedicated [USB xHCI](../api/usb.md) worker handles
control transfers, hotplug and HID reports. Keyboards share modifier and lock
logic. Pointers support relative motion and normalized absolute positions.

### Automation, networking and audio

The [automation service](../api/ai-operation-protocol.md) `aid` runs in its own user process.
It handles versioning, policy, execution and auditing. A separate restricted responder,
`/bin/intent`, classifies text locally. The gateway maps numeric labels to proposals.
Clients submit explicit operands independently. The model cannot initiate requests
or access files and devices. The kernel registers services and checks
identity and communication permissions. The desktop owns input and presentation and confirms
each file creation or application launch independently.

The kernel owns [network](../api/network.md) devices, DMA and service registration.
Only the boot instance of `netd` owns raw frames. A user event loop maintains leases,
neighbors and per-process endpoints for public requests from all CPUs.

Optional [HDA output](../api/audio.md) keeps process queues and a shared DMA
ring on the BSP. User space decodes WAV and converts rates. A worker mixes
and refills the ring using MSI notifications or timed polling.

### Threads, processes and communication

The first M3 stage supplies cooperative BSP threads sharing the kernel address
space. One permanent boot context starts with eight available worker slots.
The heap supplies groups of eight up to 32 workers. Consecutive empty trailing
groups can be freed without moving live records. Threads support
READY/RUNNING/BLOCKED/EXITED states, explicit yield and reaping after exit. Each worker maps
a 32 KiB NX stack between unmapped guard pages in a region starting at
`0xffffc10000000000`. Core scheduling uses an architecture continuation
interface with interrupts disabled during state changes and switches; the
resumed thread restores interrupts. Before switching stacks, x86-64 sets TSS
RSP0 to the incoming worker's stack top or the dedicated bootstrap entry stack.
Wait queues check conditions and enqueue
under one interrupt-disabled interval, with FIFO single/batch wakeup and
condition rechecks. Input IRQs mark blocked consumers READY; ordinary context
later yields to them while bootstrap stays runnable. Normal boot enables
two-tick preemption before starting user code. Cooperative and preemptive scheduling
share three weighted priority levels. Each pass visits eligible workers once at
most before returning to bootstrap. Wakeups retain FIFO order.
Preemption rotates workers on return from the selected timer after EOI.
The interrupted stack retains its frame until the
worker resumes through the original return path. Scheduling exclusion defers
rotation until the outermost leave. Absolute monotonic deadlines and
cancellation by ID share the same interrupt-disabled unlink path. Bootstrap
idles until an interrupt when no worker or timer is due, dispatches a bounded
timer batch and yields. Per-thread scheduling exclusion nests with interrupts
enabled. A [Ring 3 test](../development/ring3.md) runs fixed user code on
shared tables to check hardware stack switching, PIT returns and user page
protection. One or more workers can pin a
[private address space](../api/paging.md). The scheduler selects the incoming
root before switching stacks. Each [user process](../api/process.md) owns one
private root and worker. Timer preemption covers both user execution and system
calls. The parent waits for and reaps normal and fault exits. Each process
owns a bounded mailbox. Parent and child can send directly. Other senders
need the receiver's grant. Workers and user programs share monotonic sleep.
Synchronous services use a separate queue with mailbox grants for ordinary peers and
a shared cross-CPU wait lock. The caller owns the request copy. The receiver replies
using a single-use token. Expiry, revocation and exit terminate waits.
Kernel join claims ordinary workers exclusively. The process layer collects
process threads. Each CPU preserves x87, MMX and SSE2 on every switch.
The switch also preserves FS and GS. Static ELF64 loads initialize PT_TLS for
the single migratable user thread in each process. The [user linker](../api/runtime-linking.md)
lays out PIE and library TLS in that process. It resolves symbols and seals
code and RELRO before running constructors or calling the entry.

### Toolchain and bootstrap

The [native compiler](../development/native-compiler.md) produces objects, static
executables, PIEs and packages in a user process with SDK headers, ordinary VFS
publication and `pkg` startup. Host and guest share the compiler entry and
source tree. The guest preprocessor tracks file and line origins and
distinguishes SDK declarations from private declarations. The compiler builds
the firmware and device range checks against the original `boot.h`. It also
builds the memory operations, UTF-8 codec,
boot graphics, ACPI lookup, HPET access, MADT routing and the IRQ registry.
Guest-built PIT, COM1 and PS/2 controller and input drivers use the same IRQ
registry. The PS/2 driver and the Clang-built USB driver share guest-built key state.
Guest-built logging and console code handle output. The clock prefers HPET and
falls back to PIT-calibrated TSC. It exchanges per-CPU samples with atomic
loads and stores, then enforces a global monotonic floor with compare-and-swap.
The local timer uses the same clock interface.
The guest-built memory guard uses atomic fetch-add for tickets. Bit scans
locate free slab slots and timer segments. Instrumented kernels reuse the same
objects to check reclamation, growth and contention across CPUs.
The guest-built [physical page allocator](../../../kernel/src/memory/physical.c)
passes frame ranges by value and loads the initial low MiB reservation from
writable data. Early reservations are coalesced before bitmap placement.
The heap base and first input subscription ID load from writable data.
Guest-built input dispatch, text translation and newc indexing retain the
original IRQ, wait queue and boot archive interfaces.
Guest-built code also validates ELF files, initializes TLS and maps, unmaps and
seals private regions. The loader reads its thread pointer constant from
read-only storage. Guest-built [paging code](../../../kernel/src/arch/x86_64/paging.c)
takes ownership of the boot mappings, switches private roots, synchronizes shared
kernel branches and calls the SMP layer to invalidate stale translations before
frame reuse. Only instrumented page table objects carry allocation failure injection.
The guest builds the [SMP code](../../../kernel/src/arch/x86_64/smp.c) for secondary
processor startup and TLB invalidation. The [scheduler](../../../kernel/src/core/thread.c)
and [parallel dispatcher](../../../kernel/src/core/parallel.c) read matching priority
tables from read-only storage. Secondary processors publish completions with
atomic OR. The bootstrap processor collects the bitmap with one exchange.
The ordinary thread object has no wait test callback.
The guest builds [context initialization](../../../kernel/src/arch/x86_64/context.c)
and the [stack switch](../../../kernel/src/arch/x86_64/context.asm). The C source
uses `offsetof` to check the assembly offsets of the saved stack pointer,
floating-point state, FS and GS. Each new thread receives a copy of the read-only
512-byte initial image. Each switch saves and restores floating-point state eagerly.
The guest-built [exception](../../../kernel/src/arch/x86_64/exceptions.c) and
[interrupt](../../../kernel/src/arch/x86_64/interrupts.c) handlers read the assembly
tables for exceptions, IRQs and message interrupts. All CPUs share the IDT. On a
user page fault the faulting CPU reads CR2 before handing the frame to the
process service CPU. Ordinary boots retain APIC initialization and the 8259A PIC fallback.
The guest-built [descriptor code](../../../kernel/src/arch/x86_64/descriptors.c)
sets up a private GDT, 104-byte TSS, 32 KiB kernel stack and four 16 KiB IST stacks
per CPU. Each secondary CPU has a separate 32 KiB startup stack. The
[APIC driver](../../../kernel/src/arch/x86_64/apic.c) reads IA32_APIC_BASE,
checks the MADT and configures local timers, IOAPIC routes and interprocessor interrupts.
Bootstrap identifies [PCI configuration](../../../kernel/src/arch/x86_64/pci.c),
[enumeration](../../../kernel/src/drivers/pci.c) and [test code](../../../kernel/src/tests/pci.c)
by full source path. The guest builds both production units and the
[resource manager](../../../kernel/src/drivers/pci_driver.c). Enumeration exports
`pci_boot` to the driver layer for MMIO and DMA checks. The guest builds the
[block service](../../../kernel/src/core/block.c) and its [ATA](../../../kernel/src/arch/x86_64/ata.c),
[virtio-blk](../../../kernel/src/drivers/virtio_block.c) and [AHCI](../../../kernel/src/drivers/ahci.c) drivers.
The [virtio PCI transport](../../../kernel/src/drivers/virtio_pci.c) accesses 16-bit queue
indices at their declared width and fences descriptor publication before notifying the device.
The guest-built [NIC service](../../../kernel/src/core/nic.c) invokes
[virtio-net](../../../kernel/src/drivers/virtio_net.c) and [e1000](../../../kernel/src/drivers/e1000.c)
through read-only tables. The static kernel link fills in six local function addresses
per driver. The [entropy device](../../../kernel/src/drivers/virtio_rng.c) and virtio-net
share the virtio transport code.
The guest-built [mixer](../../../kernel/src/core/audio.c) sums two 32-bit channels and
clips them to 16 bits before writing the DMA ring. The [HDA driver](../../../kernel/src/drivers/hda.c)
uses two-parameter macros to access registers at the correct width.
The guest-built [xHCI driver](../../../kernel/src/drivers/xhci.c) issues a memory fence
after publishing transfers. The [USB service](../../../kernel/src/drivers/usb.c) handles
hotplug and keyboard LEDs. The [HID decoder](../../../kernel/src/drivers/input/usb_hid.c)
produces key and pointer events. USB and PS/2 share the [keymap](../../../common/text/keymap.c).
The guest-built [display service](../../../kernel/src/graphics/display.c) and
[virtio-gpu driver](../../../kernel/src/drivers/virtio_gpu.c) retain the desktop interface.
[VirGL](../../../kernel/src/drivers/virgl.c) stores fixed shaders in read-only data.
Block enums compute command offsets and static assertions check buffer capacity.
The guest-built [VFS](../../../kernel/src/fs/vfs.c) uses the production
[FAT32](../../../kernel/src/fs/fat32.c) path for [long names](../../../kernel/src/fs/fat_name.c)
and the [transaction journal](../../../kernel/src/fs/fat_transaction.c).
Tests interrupt a multi-batch cluster release, reboot and verify journal recovery,
both FAT copies and file and pipe I/O across two CPUs.
The same compiler builds [processes](../../../kernel/src/core/process.c),
[system calls](../../../kernel/src/core/syscall.c), [mailboxes](../../../kernel/src/core/ipc.c),
[service requests](../../../kernel/src/core/request.c) and [program launch](../../../kernel/src/core/program.c).
Launch copies arguments onto the kernel heap. Successful launches, bad pointers and
overlong strings share a cleanup path. The process cache starts with 3160-byte
objects aligned to eight bytes. PID and request token counters each start at one.
The [entry source](../../../kernel/src/main.c) is shared by ordinary boots and bootstrap
tests. The guest-built `kmain` keeps boot information in static storage. Before
linking, compare the scheduler and test selection with the entry macros from CMake.
The guest compiles the [boot adapter](../../../kernel/src/boot/limine_boot.c) with the original
[protocol header](../../../third_party/limine/limine.h). The base revision and eight requests lie between
the start and end markers. To start a secondary CPU, the adapter stores its index before publishing
the callback with release ordering. The normal kernel list contains 72 C and seven assembly objects,
all built in the guest. SDK generation rejects unmapped sources.
The [kernel linker](../../../user/compiler/kernel.c) reads the objects in list order.
It groups input snapshots in shared allocations and uses the same bytes in both
passes to produce a static higher-half kernel.
Bootstrap tests compare it with LLD
before passing the guest output to Limine.
The loader validates [directory revisions](../api/storage.md) of the consulted
package directories while allowing redirected output elsewhere.
The kernel reports call numbers via [ABI discovery](../api/process.md). Libraries
version their SONAMEs. [Compatibility checks](compatibility-policy.md) cover
target declarations, dynamic exports and runtime behavior.

### Boot archive and application loading

Ordinary boots use a host-built newc archive. The guest utility `mkinit`
can build the same [boot filesystem](../development/user-programs.md).
The optional SDK provides `user.sh` to rebuild 23 static system programs and
`user.map` to select their ELF files. Counter uses the window protocol and
`net` sends requests to the guest-built `netd`. Bootstrap tests check entry points and
all code relocations before booting the archive. The five test builds of `init` and
the network test build of `netd` must match their CMake definitions. The ordinary
daemon omits the test-only `STOP` request. The remaining user programs and
initial boot media still depend on the host build.
Both writers and the kernel use the same [limits](../../../include/scene/newc.h).
The index references names and contents in the boot module. Parent handles,
ordinals and file slots occupy 16 bits each.
After byte comparison, bootstrap tests have Limine load it as a separate
module alongside the guest-linked kernel. The kernel indexes read-only files
and implicit directories, maps static ELF64 segments
and builds the argument stack. The runtime calls `main` from `_start`.
The immutable `/bin/pkg` embeds the same linker to resolve
[packages](../development/packages.md), private libraries and user runtimes.
FAT32 publishes each version separately. System applications stay archive-only.
Ordinary boot runs `/bin/init`, which spawns and waits for `/bin/echo`.
Init then launches and waits for the desktop.

### Storage and shell

The M4 [block layer](../api/storage.md) checks requests and queues
transfers for a schedulable BSP worker. The x86-64 layer owns legacy ATA ports,
identification and PIO commands. The validation disk is separate from boot media.
The VFS unifies the read-only boot archive, serial console and optional FAT32
volume. Each process has its own working directory and descriptor table.
Children inherit entries sharing open-file offsets. FIFO volume ownership
spans FAT32 journal operations and device waits. The VFS walks each component
and tracks live tables to protect working directories and open files from
removal. Ancestor clusters prevent directory cycles. Private creations can be
published or discarded by descriptor. FAT32 manages entries, mirror checks
and cluster reclamation. The project data volume reserves space for up to
23 original sectors per batch. Directory moves, data writes and both FATs share
the same recovery path. Mount replays interrupted batches before resuming
long chain releases from the last committed cursor.
VFAT long names and aliases share one entry. The kernel compares names with
Unicode simple case folding and allocates contiguous entry groups across
fragmented FAT chains in one transaction. Legacy LIST keeps its output bound.
Each FAT commit advances a mount revision. The VFS can atomically check it
before a path operation to protect replacements from stale selections.
Private staging can track its own commits. An intervening commit blocks
further writes and publication by name during a tracked copy.
Pipe endpoints close on exit. Pipe transfers wait outside scheduling exclusion
and recheck readiness after entering it. The standalone `/bin/sh` parses
commands, sets up pipes and redirections and waits for children in user space.

### Window server and desktop apps

The M5 [window server](../api/desktop.md) runs in its own `/bin/desktop`
process. The kernel restricts mode queries, rectangle transfers and input
to that service. It composites windows and the pointer in user space and
routes keys and clicks to clients through IPC. Two pipes connect
`/bin/terminal` to `/bin/sh`. The separate `/bin/counter` owns its state.
Start launches processes from the application catalogue. Clients request their
size and text preferences. The server tracks stacking, paired pixel buffers
and an outgoing queue by PID. `/bin/calculator` shares its evaluator with `calc`.
Files runs in `/bin/browse` and uses the ordinary [VFS](../api/storage.md)
to enumerate entries, check revisions, hold stable readers and publish copies.
The compositor delegates path handling to clients.
The desktop holds a session clipboard in user space. Focus and keyboard
gestures control transfers. Clients own selection, validation and edits.
File drag and drop uses separate pointer capture and transfer tokens to relay an
absolute path and revision. The recipient checks the revision and owns the action.
The desktop keeps the recipient PID private and delegates file I/O to clients.
Desktop, Files and Terminal share [user-space segmentation and NFC](../api/input-events.md).
Only the display copy is normalized. Disk paths, clipboard and process arguments
keep the original bytes. Kernel filename case folding is unchanged.
`/bin/settings` edits versioned display and input preferences through the
[window protocol](../api/desktop.md). The desktop persists its own preferences
and synchronizes clients that request theme updates. Composition, hit testing
and damage share a logical-to-physical mapping. The optional
[VirGL renderer](../development/virtio-gpu.md) consumes rectangles from the
desktop through PRESENT, PRESENT_SCALED and COMPOSE. The desktop owns window
stacking, decoration and clipping. A kernel-defined pipeline handles sampling
PROJECT accepts upright textured planes with independent edge depths. The GPU
performs perspective interpolation and depth testing. Desktop picking uses the
same vertices. Focus stays unchanged until the user confirms a selection.
and alpha blending. Clients still submit drawing commands to the desktop.
The firmware display remains live if this second PCI endpoint fails.
An explicit console request or an unusable framebuffer skips PS/2 probing
and display grants. COM1 wakes readers through IRQ4. Init launches, reaps
and restarts the same `/bin/sh` with standard streams, files and pipes.
If serial input is unavailable too, init exits and the kernel keeps scheduling.

### SMP scheduling and device buses

[SMP kernel dispatch](../development/kernel-threads.md) in M6 shares worker IDs,
guarded stacks and reclamation. APs use a common ready set and local timer
preemption. The [desktop](../api/desktop.md) uses these workers for large blits.
User threads carry their private root and guarded stack between CPUs. Each CPU
tracks its active root. It leaves the old root and stack before publishing
the next dispatch. The BSP handles process lifecycle, paths and controller commands.
APs can transfer pipe data, check readiness, read archives, read or write
open FAT32 files and seek on shared descriptors.
All scheduling CPUs can serve IPC and identity queries under the wait predicate
lock, including the process registry and permission checks.
Affinity applies to user execution. Clock and CPU queries run locally.

M6 matches the [MADT and boot CPU list](../api/boot-contract.md) and selects
an IOAPIC and local pin by GSI interval. Device interrupts still target the BSP.

M6 separates x86 configuration access from generic [PCI discovery](../api/pci.md).
The BSP publishes the read-only inventory before starting APs. Kernel work
can serialize fresh configuration reads. Processes receive fixed-size identity
records. Device memory and I/O ports remain under kernel control.
Optional [virtio-blk and AHCI drivers](../api/storage.md) use the synchronous
block layer, journal and FAT32. A separate virtio transport handles modern PCI
capabilities, feature negotiation, queues and interrupts. AHCI submits LBA48
commands on one slot of a dedicated adapter and verifies the disk again
after errors. Only driver-owned DMA pages are
published to the device. Copy results on completion and retain resources if
reset is unconfirmed.
