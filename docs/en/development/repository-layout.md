# Repository layout and source index

Start with the program entry point for a feature, then follow the links to shared code.
See [system architecture](../project/architecture.md) for boot order, process relationships
and how a keystroke reaches the screen.

[Directory overview](#directory-overview) · [Built-in GUI apps](#built-in-gui-apps) · [Desktop and windows](#desktop-and-windows) · [Text and input methods](#text-and-input-methods) · [Command-line programs](#command-line-programs) · [System services](#system-services) · [Kernel and drivers](#kernel-and-drivers) · [Runtime and toolchain](#runtime-and-toolchain) · [Build and verification](#build-and-verification)

## Directory overview

Source paths start at the SceneOS root unless a table specifies a subdirectory. A leading `/` denotes a path
inside SceneOS. For example, `/bin/browse` comes from [user/programs/browse.c](../../../user/programs/browse.c).
Its host build output is `build/<preset>/bin/browse.elf`.

```text
boot/                   Limine boot configuration
cmake/toolchains/       Host cross-compilation toolchains
include/scene/          Shared ABI, key codes, text interfaces and archive limits
common/                 Memory operations, key mapping and UTF-8 shared by both sides
kernel/include/scene/   Interfaces between kernel modules
kernel/src/             Kernel entry, platform, memory, scheduling, drivers, filesystems and tests
kernel/linker/          Kernel linker scripts
user/programs/          Built-in program entry files and test programs
user/desktop/           Window manager, desktop shell and composition
user/browser/           Files list, text handling and views
user/graphics/          Drawing, fonts, text layout, Pinyin and pointer
user/include/           User libraries, window protocol and control headers
user/libc/              System call wrappers and shared user code
user/arch/x86_64/       User entry and system call assembly
user/network/           User-space network stack
user/automation/        Automation gateway, policy, model and review
user/loader/            Dynamic linking, runtime lookup and packages
user/compiler/          Native C compiler, assembler and linker
user/units/             Versioned unit conversion app and libraries
user/examples/          Native compiler examples
tools/                  Host builds, boot media, asset generation and regression tools
compat/x86_64/          ABI baseline and historical binaries
third_party/            Limine, fonts, Unicode and input data
docs/zh/  docs/en/      Peer project, development and API guides
.github/workflows/      Continuous integration
```

`build/` holds generated files and `.scene-sdk/` holds local tools. Both are untracked.
See [THIRD_PARTY.md](../../../THIRD_PARTY.md) for sources and licenses. The neighboring NNOS
repository is a read-only reference. Keep its artifacts and full source tree out of SceneOS.

## Built-in GUI apps

The Start catalog lives in `applications[]` in [user/desktop/windows.c](../../../user/desktop/windows.c).
Window names, executable paths and source names can differ. See [Desktop and windows](#desktop-and-windows) for the desktop process itself.

| Window and executable | Source entry | Features and related code |
| --- | --- | --- |
| Terminal `/bin/terminal` | [`user/programs/terminal.c`](../../../user/programs/terminal.c) | Reflow, scrollback, history, selection and font size. `start_shell()` connects to [`user/programs/sh.c`](../../../user/programs/sh.c) |
| Counter `/bin/counter` | [`user/programs/counter.c`](../../../user/programs/counter.c) | Counter, reset, pointer and keyboard actions. Button behavior lives in [`user/include/buttons.h`](../../../user/include/buttons.h) |
| Calculator `/bin/calculator` | [`user/programs/calculator.c`](../../../user/programs/calculator.c) | GUI calculator and keypad. Shares its evaluator with `calc` in [`user/libc/arithmetic.c`](../../../user/libc/arithmetic.c) |
| Files `/bin/browse` | [`user/programs/browse.c`](../../../user/programs/browse.c) | Navigation, address bar, preview, copy, move, rename and delete. Shared file copy code lives in [`user/libc/copy.c`](../../../user/libc/copy.c) |
| Settings `/bin/settings` | [`user/programs/settings.c`](../../../user/programs/settings.c) | Settings form, draft changes and close confirmation. The desktop applies and stores changes in [`user/desktop/preferences.c`](../../../user/desktop/preferences.c) |

**For Files**, follow `handle()` and `act()` in `browse.c` to the requested operation.
The [browser state](../../../user/browser/browser.h), [directory reads and scrolling](../../../user/browser/list.c),
[path and name editing](../../../user/browser/text.c) and [list and dialog drawing](../../../user/browser/view.c)
are separate. [files.c](../../../user/programs/files.c) is a test client for `--files`.

## Desktop and windows

The main loop for `/bin/desktop` is in [user/programs/desktop.c](../../../user/programs/desktop.c).
`keyboard()`, `input()` and `route_pointer()` route input. `draw_window()` paints the
caption and frame. `compose()` combines the scene. Clients and the desktop share the
[window protocol](../../../user/include/window.h). [windows.h](../../../user/desktop/windows.h) defines the desktop's internal window state.

| Behavior | Source under `user/` |
| --- | --- |
| Catalog, launch, focus, minimize, close, event queues and reaping | [`desktop/windows.c`](../../../user/desktop/windows.c) |
| Start search, taskbar, previews and Windows key shortcuts | [`desktop/start.c`](../../../user/desktop/start.c), [`desktop/launcher.c`](../../../user/desktop/launcher.c) |
| Shortcut placement and `/data/ICONS.CFG`, shared icon drawing | [`desktop/shortcuts.c`](../../../user/desktop/shortcuts.c), [`desktop/icons.c`](../../../user/desktop/icons.c) |
| Move, resize, maximize, snap and restore | [`desktop/geometry.c`](../../../user/desktop/geometry.c) |
| Context menus, Alt+Space, Shift+F10 and menu dispatch | [`desktop/system_menu.c`](../../../user/desktop/system_menu.c) |
| Alt+Tab, F7, thumbnails and F6 perspective switcher | [`desktop/switcher.c`](../../../user/desktop/switcher.c) |
| DPI, coordinate conversion, client sizing, presentation and layer caches | [`desktop/output.c`](../../../user/desktop/output.c), [`desktop/layers.c`](../../../user/desktop/layers.c) |
| Theme, input preferences and guarded `/data/SCENE.CFG` updates | [`desktop/preferences.c`](../../../user/desktop/preferences.c), [`include/preferences.h`](../../../user/include/preferences.h), [`libc/theme.c`](../../../user/libc/theme.c) |
| Control capture, release, Tab order, close prompts and scrollbars | [`desktop/controls.c`](../../../user/desktop/controls.c), [`include/buttons.h`](../../../user/include/buttons.h), [`include/dialog.h`](../../../user/include/dialog.h), [`include/scrollbar.h`](../../../user/include/scrollbar.h) |
| Selection, session clipboard, file drag and drop, client transfer chunks | [`desktop/selection.c`](../../../user/desktop/selection.c), [`desktop/clipboard.c`](../../../user/desktop/clipboard.c), [`desktop/drag.c`](../../../user/desktop/drag.c), [`libc/clipboard.c`](../../../user/libc/clipboard.c) |

## Text and input methods

| Feature | Source from repository root |
| --- | --- |
| Physical keys, modifiers, layouts, dead keys and UTF-8 | [`include/scene/keys.h`](../../../include/scene/keys.h), [`common/text/keymap.c`](../../../common/text/keymap.c), [`common/text/utf8.c`](../../../common/text/utf8.c) |
| Pinyin candidates, phrases and Unicode code point entry | [`user/graphics/pinyin.c`](../../../user/graphics/pinyin.c), [`user/graphics/phrases.c`](../../../user/graphics/phrases.c), [`user/desktop/codepoint.c`](../../../user/desktop/codepoint.c) |
| Glyph loading, widths, outline rasterization, antialiasing and font metrics | [`user/graphics/cells.c`](../../../user/graphics/cells.c), [`user/graphics/outline.c`](../../../user/graphics/outline.c), [`user/include/font.h`](../../../user/include/font.h) |
| Graphemes and NFC, text runs, bidirectional layout and Arabic joining | [`user/graphics/unicode.c`](../../../user/graphics/unicode.c), [`user/graphics/text_run.c`](../../../user/graphics/text_run.c), [`user/graphics/bidi.c`](../../../user/graphics/bidi.c), [`user/graphics/joining.c`](../../../user/graphics/joining.c) |
| Drawing primitives, glyph blending, wallpaper and pointer | [`user/graphics/draw.c`](../../../user/graphics/draw.c), [`user/include/draw.h`](../../../user/include/draw.h) |
| Offline font, dictionary, Unicode and direction table generation | [`tools/text_assets.py`](../../../tools/text_assets.py), [`tools/outline_font.py`](../../../tools/outline_font.py), [`tools/unicode_tables.py`](../../../tools/unicode_tables.py), [`tools/direction_tables.py`](../../../tools/direction_tables.py) |

## Command-line programs

[sh.c](../../../user/programs/sh.c) parses commands, sets up pipes and redirection, and waits for children.
`execute()` handles `cd`, `help` and `exit` internally. In `echo hello | upper`, `pipeline()`
connects two separate programs. Terminal displays the output.

| Executable | Source entry | Purpose and related code |
| --- | --- | --- |
| `/bin/sh` | [`user/programs/sh.c`](../../../user/programs/sh.c) | Interactive shell, `-c` commands and `-e` batch execution |
| `/bin/echo`, `/bin/cat` | [`user/programs/echo.c`](../../../user/programs/echo.c), [`user/programs/cat.c`](../../../user/programs/cat.c) | Print arguments, read files or standard input |
| `/bin/upper`, `/bin/wc` | [`user/programs/upper.c`](../../../user/programs/upper.c), [`user/programs/wc.c`](../../../user/programs/wc.c) | Uppercase ASCII, count lines, words and bytes |
| `/bin/ls`, `/bin/pwd` | [`user/programs/ls.c`](../../../user/programs/ls.c), [`user/programs/pwd.c`](../../../user/programs/pwd.c) | List a directory, print the working directory |
| `/bin/mkdir`, `/bin/rmdir`, `/bin/rm` | [`user/programs/mkdir.c`](../../../user/programs/mkdir.c), [`user/programs/rmdir.c`](../../../user/programs/rmdir.c), [`user/programs/rm.c`](../../../user/programs/rm.c) | Create a directory, remove an empty directory, remove a file. Shared argument handling in [`user/include/path_tool.h`](../../../user/include/path_tool.h) |
| `/bin/cp`, `/bin/mv` | [`user/programs/cp.c`](../../../user/programs/cp.c), [`user/programs/mv.c`](../../../user/programs/mv.c) | Copy, move and rename. Destination handling in [`user/include/transfer_tool.h`](../../../user/include/transfer_tool.h) |
| `/bin/sleep` | [`user/programs/sleep.c`](../../../user/programs/sleep.c) | Sleep for a specified duration |
| `/bin/calc` | [`user/programs/calc.c`](../../../user/programs/calc.c) | Dynamically linked calculator. Expression evaluation in [`user/libc/arithmetic.c`](../../../user/libc/arithmetic.c) |
| `/bin/cpu`, `/bin/lspci`, `/bin/abi` | [`user/programs/cpu.c`](../../../user/programs/cpu.c), [`user/programs/lspci.c`](../../../user/programs/lspci.c), [`user/programs/abi.c`](../../../user/programs/abi.c) | Inspect or set CPU affinity, list PCI devices, query ABI support |
| `/bin/play` | [`user/programs/play.c`](../../../user/programs/play.c) | Read WAV, convert sample rates and submit PCM |
| `/bin/net` | [`user/programs/net.c`](../../../user/programs/net.c) | Network diagnostics and transfers. Client API and DNS in [`user/libc/net.c`](../../../user/libc/net.c), [`user/libc/dns.c`](../../../user/libc/dns.c) |
| `/bin/ai` | [`user/programs/ai.c`](../../../user/programs/ai.c) | Automation client. Request wrapper in [`user/libc/automation.c`](../../../user/libc/automation.c) |
| `/bin/pkg` | [`user/programs/pkg.c`](../../../user/programs/pkg.c) | Check, install, run, select and roll back packages |
| `/bin/cc` | [`user/programs/cc.c`](../../../user/programs/cc.c) | Native C compiler, assembler and linker. Includes compiler sources with `main()` in [`user/compiler/driver.c`](../../../user/compiler/driver.c) |
| `/bin/mkinit` | [`user/programs/mkinit.c`](../../../user/programs/mkinit.c) | Build a newc boot archive from a manifest, by default `/share/sdk/boot.list` |

## System services

`scene_program_boot()` in [program.c](../../../kernel/src/core/program.c) starts system processes.
`launch()` uses the resolved image and caller to determine special privileges.
The table also covers the classifier started by `aid` and the interpreter loaded with dynamic programs.

| Executable | Source entry | Role |
| --- | --- | --- |
| `/bin/init` | [`user/programs/init.c`](../../../user/programs/init.c) | Start and wait for the desktop or run the serial console shell |
| `/bin/desktop` | [`user/programs/desktop.c`](../../../user/programs/desktop.c) | Window service, desktop shell, input dispatch and composition |
| `/bin/netd` | [`user/programs/netd.c`](../../../user/programs/netd.c) | Network service loop. Protocol stack in [`user/network/`](../../../user/network/) |
| `/bin/aid` | [`user/programs/aid.c`](../../../user/programs/aid.c) | Automation service. Dispatch, policy and auditing in [`user/automation/gateway.c`](../../../user/automation/gateway.c), [`user/automation/actions.c`](../../../user/automation/actions.c) |
| `/bin/intent` | [`user/programs/intent.c`](../../../user/programs/intent.c) | Restricted local intent classification. Classifier in [`user/automation/classifier.c`](../../../user/automation/classifier.c) |
| `/bin/ld-scene` | [`user/programs/ld-scene.c`](../../../user/programs/ld-scene.c) | Dynamic linker running in the target process. Startup logic in [`user/loader/start.c`](../../../user/loader/start.c) |

**Networking** splits NIC access and DMA in the kernel from [IPv4 and ARP](../../../user/network/ipv4.c),
[DHCP](../../../user/network/dhcp.c), [requests and UDP](../../../user/network/service.c), [TCP](../../../user/network/tcp.c)
and [stream operations](../../../user/network/stream.c) in `netd`. See the [network API](../api/network.md).

**Automation** requests follow the [scene.ai/1 protocol](../api/ai-operation-protocol.md) and [JSON schema](../../scene.ai-1.schema.json).
The [parser](../../../user/automation/json.c) reads JSON. The [proposal module](../../../user/automation/propose.c) starts and queries `intent`.
The [host tool](../../../tools/intent_model.py) builds the index from [intent data](../../../user/automation/intents.json).
Review spans the [service request](../../../user/automation/review.c) and [desktop confirmation and history](../../../user/desktop/review.c).

## Kernel and drivers

[Limine configuration](../../../boot/limine.conf) names the boot files. The [kernel linker script](../../../kernel/linker/x86_64.ld)
selects [kmain](../../../kernel/src/main.c) as the entry. Find kernel interfaces in [kernel/include/scene/](../../../kernel/include/scene/)
and the lists of ordinary and test sources in [kernel/CMakeLists.txt](../../../kernel/CMakeLists.txt).

### Platform and kernel core

| Responsibility | Source under `kernel/src/` |
| --- | --- |
| Limine information and firmware or device address range validation | [`boot/limine_boot.c`](../../../kernel/src/boot/limine_boot.c), [`boot/ranges.c`](../../../kernel/src/boot/ranges.c) |
| GDT, TSS, IDT and exception entry | [`arch/x86_64/descriptors.c`](../../../kernel/src/arch/x86_64/descriptors.c), [`arch/x86_64/descriptors.asm`](../../../kernel/src/arch/x86_64/descriptors.asm), [`arch/x86_64/exceptions.c`](../../../kernel/src/arch/x86_64/exceptions.c), [`arch/x86_64/exceptions.asm`](../../../kernel/src/arch/x86_64/exceptions.asm) |
| ACPI tables, MADT, APIC and multi-CPU startup | [`arch/x86_64/acpi.c`](../../../kernel/src/arch/x86_64/acpi.c), [`arch/x86_64/madt.c`](../../../kernel/src/arch/x86_64/madt.c), [`arch/x86_64/apic.c`](../../../kernel/src/arch/x86_64/apic.c), [`arch/x86_64/smp.c`](../../../kernel/src/arch/x86_64/smp.c) |
| Interrupt entry, dispatch, IRQ registration and halt | [`arch/x86_64/interrupts.asm`](../../../kernel/src/arch/x86_64/interrupts.asm), [`arch/x86_64/interrupts.c`](../../../kernel/src/arch/x86_64/interrupts.c), [`core/irq.c`](../../../kernel/src/core/irq.c), [`arch/x86_64/halt.asm`](../../../kernel/src/arch/x86_64/halt.asm) |
| PIT, HPET, TSC, monotonic time and per-CPU offset correction | [`arch/x86_64/timer.c`](../../../kernel/src/arch/x86_64/timer.c), [`arch/x86_64/hpet.c`](../../../kernel/src/arch/x86_64/hpet.c), [`arch/x86_64/tsc.c`](../../../kernel/src/arch/x86_64/tsc.c), [`core/clock.c`](../../../kernel/src/core/clock.c) |
| Local timer, idle wakeups and timer callback queue | [`core/local_timer.c`](../../../kernel/src/core/local_timer.c), [`core/timer_queue.c`](../../../kernel/src/core/timer_queue.c) |
| Physical pages and reservations, page tables, private address spaces and anonymous mappings | [`memory/physical.c`](../../../kernel/src/memory/physical.c), [`arch/x86_64/paging.c`](../../../kernel/src/arch/x86_64/paging.c), [`memory/regions.c`](../../../kernel/src/memory/regions.c) |
| Cross-CPU memory lock, heap and slab caches | [`memory/guard.c`](../../../kernel/src/memory/guard.c), [`memory/heap.c`](../../../kernel/src/memory/heap.c), [`memory/slab.c`](../../../kernel/src/memory/slab.c) |
| Scheduling, preemption, wait queues and secondary CPU dispatch | [`core/thread.c`](../../../kernel/src/core/thread.c), [`core/parallel.c`](../../../kernel/src/core/parallel.c) |
| Context setup, switching and user-mode entry | [`arch/x86_64/context.c`](../../../kernel/src/arch/x86_64/context.c), [`arch/x86_64/context.asm`](../../../kernel/src/arch/x86_64/context.asm), [`arch/x86_64/user.asm`](../../../kernel/src/arch/x86_64/user.asm) |
| Boot archive index, ELF64 loading and program launch | [`core/initramfs.c`](../../../kernel/src/core/initramfs.c), [`core/elf.c`](../../../kernel/src/core/elf.c), [`core/program.c`](../../../kernel/src/core/program.c) |
| Process creation, authorization, exit, reaping and syscall dispatch | [`core/process.c`](../../../kernel/src/core/process.c), [`core/syscall.c`](../../../kernel/src/core/syscall.c) |
| Asynchronous mailboxes, synchronous requests and service registry | [`core/ipc.c`](../../../kernel/src/core/ipc.c), [`core/request.c`](../../../kernel/src/core/request.c) |
| Kernel log, serial console and serial hardware | [`core/log.c`](../../../kernel/src/core/log.c), [`core/console.c`](../../../kernel/src/core/console.c), [`arch/x86_64/serial.c`](../../../kernel/src/arch/x86_64/serial.c) |

### Storage, input and devices

| Responsibility | Source under `kernel/src/` |
| --- | --- |
| VFS path resolution, file descriptors, pipes and file operations | [`fs/vfs.c`](../../../kernel/src/fs/vfs.c) |
| FAT32 data and directories, VFAT long names, sector journal and recovery | [`fs/fat32.c`](../../../kernel/src/fs/fat32.c), [`fs/fat_name.c`](../../../kernel/src/fs/fat_name.c), [`fs/fat_transaction.c`](../../../kernel/src/fs/fat_transaction.c) |
| Block request queue, ATA PIO, AHCI and virtio-blk | [`core/block.c`](../../../kernel/src/core/block.c), [`arch/x86_64/ata.c`](../../../kernel/src/arch/x86_64/ata.c), [`drivers/ahci.c`](../../../kernel/src/drivers/ahci.c), [`drivers/virtio_block.c`](../../../kernel/src/drivers/virtio_block.c) |
| PCI configuration, enumeration, resources, DMA and MSI/MSI-X | [`arch/x86_64/pci.c`](../../../kernel/src/arch/x86_64/pci.c), [`drivers/pci.c`](../../../kernel/src/drivers/pci.c), [`drivers/pci_driver.c`](../../../kernel/src/drivers/pci_driver.c) |
| Virtio PCI transport and entropy device | [`drivers/virtio_pci.c`](../../../kernel/src/drivers/virtio_pci.c), [`drivers/virtio_rng.c`](../../../kernel/src/drivers/virtio_rng.c) |
| Input queues, legacy text translation, key and modifier state | [`core/input.c`](../../../kernel/src/core/input.c), [`core/text_input.c`](../../../kernel/src/core/text_input.c), [`drivers/input/key_state.c`](../../../kernel/src/drivers/input/key_state.c) |
| PS/2 controller, keyboard and mouse | [`drivers/input/ps2_controller.c`](../../../kernel/src/drivers/input/ps2_controller.c), [`drivers/input/ps2_keyboard.c`](../../../kernel/src/drivers/input/ps2_keyboard.c), [`drivers/input/ps2_mouse.c`](../../../kernel/src/drivers/input/ps2_mouse.c) |
| PS/2 scan code and mouse packet decoding | [`drivers/input/ps2_keyboard_protocol.c`](../../../kernel/src/drivers/input/ps2_keyboard_protocol.c), [`drivers/input/ps2_mouse_protocol.c`](../../../kernel/src/drivers/input/ps2_mouse_protocol.c) |
| xHCI, USB hotplug and HID keyboard or pointer reports | [`drivers/xhci.c`](../../../kernel/src/drivers/xhci.c), [`drivers/usb.c`](../../../kernel/src/drivers/usb.c), [`drivers/input/usb_hid.c`](../../../kernel/src/drivers/input/usb_hid.c) |
| Boot scene, display authorization, input reads and presentation | [`graphics/framebuffer.c`](../../../kernel/src/graphics/framebuffer.c), [`graphics/display.c`](../../../kernel/src/graphics/display.c) |
| Virtio GPU and VirGL rendering | [`drivers/virtio_gpu.c`](../../../kernel/src/drivers/virtio_gpu.c), [`drivers/virgl.c`](../../../kernel/src/drivers/virgl.c) |
| NIC service, virtio-net and e1000 | [`core/nic.c`](../../../kernel/src/core/nic.c), [`drivers/virtio_net.c`](../../../kernel/src/drivers/virtio_net.c), [`drivers/e1000.c`](../../../kernel/src/drivers/e1000.c) |
| Audio queues, mixing and HDA output | [`core/audio.c`](../../../kernel/src/core/audio.c), [`drivers/hda.c`](../../../kernel/src/drivers/hda.c) |

**Trace a file operation** from [copy_file](../../../user/libc/copy.c), shared by Files and `cp`.
The [runtime](../../../user/libc/runtime.c) wraps reads and writes. The kernel dispatches from
`scene_syscall()` to `scene_vfs_call()`. The archive supplies read-only boot files. Writes
to `/data` pass through FAT32, the block layer and the selected disk driver. See the
[storage API](../api/storage.md) for revisions and publication.

## Runtime and toolchain

**To trace a system call**, look up the number and structures in [abi.h](../../../include/scene/abi.h)
and the user declaration in [scene.h](../../../user/include/scene.h). [libc/runtime.c](../../../user/libc/runtime.c)
calls [scene_raw_call](../../../user/arch/x86_64/runtime.asm), which executes `int 0x81` to enter the
[interrupt stub](../../../kernel/src/arch/x86_64/interrupts.asm). The [dispatcher](../../../kernel/src/arch/x86_64/interrupts.c)
handles fast paths and permission checks. Regular calls reach [scene_syscall](../../../kernel/src/core/syscall.c).
See [processes and system calls](../api/process.md).

| Feature | Source |
| --- | --- |
| Static ELF64 layout, `_start` calling `main()` | [`user/x86_64.ld`](../../../user/x86_64.ld), [`user/arch/x86_64/runtime.asm`](../../../user/arch/x86_64/runtime.asm) |
| Shared memory operations and user string functions | [`common/arch/x86_64/memory.asm`](../../../common/arch/x86_64/memory.asm), [`common/memory.c`](../../../common/memory.c), [`user/libc/string.c`](../../../user/libc/string.c) |
| Dynamic targets and shared libraries, ELF mapping, dynamic tables and relocation | [`user/loader/runtime.cmake`](../../../user/loader/runtime.cmake), [`user/loader/image.c`](../../../user/loader/image.c), [`user/loader/dynamic.c`](../../../user/loader/dynamic.c), [`user/loader/relocate.c`](../../../user/loader/relocate.c) |
| Dependency search, startup and thread-local storage | [`user/loader/search.c`](../../../user/loader/search.c), [`user/loader/start.c`](../../../user/loader/start.c), [`user/loader/tls.c`](../../../user/loader/tls.c) |
| Package format, version storage and host packaging | [`user/loader/package.c`](../../../user/loader/package.c), [`user/loader/store.c`](../../../user/loader/store.c), [`tools/package.py`](../../../tools/package.py) |
| App and library sources for `/share/units1.spk` and `/share/units2.spk` | [`user/units/main.c`](../../../user/units/main.c), [`user/units/units.c`](../../../user/units/units.c) |
| C preprocessing, lexing, declarations and expressions | [`user/compiler/preprocess.c`](../../../user/compiler/preprocess.c), [`user/compiler/lexer.c`](../../../user/compiler/lexer.c), [`user/compiler/declaration.c`](../../../user/compiler/declaration.c), [`user/compiler/expression.c`](../../../user/compiler/expression.c) |
| AMD64 code generation, object files and linking, ELF64 output | [`user/compiler/amd64.c`](../../../user/compiler/amd64.c), [`user/compiler/object.c`](../../../user/compiler/object.c), [`user/compiler/elf.c`](../../../user/compiler/elf.c) |
| Assembly macro expansion, instruction encoding and kernel linking | [`user/compiler/macros.c`](../../../user/compiler/macros.c), [`user/compiler/assembler.c`](../../../user/compiler/assembler.c), [`user/compiler/kernel.c`](../../../user/compiler/kernel.c) |
| Boot archive limits and manifest, `/share/primes.c` example | [`include/scene/newc.h`](../../../include/scene/newc.h), [`tools/newc.py`](../../../tools/newc.py), [`user/examples/primes.c`](../../../user/examples/primes.c) |

`calc` is a dynamic program that depends on `/share/scene-arithmetic@1` and `/share/scene-c@1`.
The GUI `calculator` links the same arithmetic source statically. See [runtime linking](../api/runtime-linking.md),
[packages](packages.md) and the [native compiler](native-compiler.md).

## Build and verification

**To check whether a program ships with the system**, follow its build, archive entry and launch path.

1. [Top-level CMake](../../../CMakeLists.txt), [presets](../../../CMakePresets.json) and the [cross toolchain](../../../cmake/toolchains/x86_64-clang.cmake) configure the build. In [user/CMakeLists.txt](../../../user/CMakeLists.txt), `scene_user_program(name)` builds from `user/programs/<name>.c`. Check `target_sources` for other modules and [runtime.cmake](../../../user/loader/runtime.cmake) for dynamic programs.
2. In [tools/scenectl.py](../../../tools/scenectl.py), `prepare_boot_tree()` selects the 34 ordinary `/bin` programs and `/share` resources. `initramfs_bytes()` generates the contents of `build/<preset>/media-root/boot/initramfs.cpio`. In SceneOS, run `ls /bin` for the executables or `cat /share/sdk/boot.list` for the manifest.
3. Start uses the [application catalog `applications[]`](../../../user/desktop/windows.c) and the search aliases in [start.c](../../../user/desktop/start.c). The shell resolves command names in [resolve_command()](../../../user/programs/sh.c). See [system services](#system-services) for system processes.

**To identify test-only code**, check the `SCENEOS_*_SELF_TEST` conditions in [user/CMakeLists.txt](../../../user/CMakeLists.txt).
For example, `--programs` uses [lifecycle.c](../../../user/programs/lifecycle.c) and adds [Unicode conformance](../../../user/graphics/conformance.c)
and [bidirectional layout tests](../../../user/graphics/bidi_test.c) to the desktop.
[commands.c](../../../user/programs/commands.c) drives `--shell`. Find kernel tests in
[kernel/src/tests/](../../../kernel/src/tests/) and historical binaries and the ABI baseline in [compat/x86_64/](../../../compat/x86_64/).

**Host scripts** run from the repository root and call [scenectl.py](../../../tools/scenectl.py).
On Windows, [bootstrap.ps1](../../../bootstrap.ps1), [build.ps1](../../../build.ps1) and [run.ps1](../../../run.ps1) prepare tools, build and launch.
The Linux and macOS equivalents are [bootstrap.sh](../../../bootstrap.sh), [build.sh](../../../build.sh) and [run.sh](../../../run.sh).

Pass one option at a time after `python tools/scenectl.py smoke`, for example `python tools/scenectl.py smoke --file-manager`.

| Area | Individual smoke options |
| --- | --- |
| Ordinary desktop, shortcuts, window size and display mode | `--desktop`, `--windows`, `--resize`, `--display-mode` |
| Icons, Start and taskbar, preferences | `--shortcuts`, `--launcher`, `--settings` |
| Files window, file operations, clipboard and dragging | `--file-manager`, `--files`, `--clipboard`, `--drag-drop` |
| Unicode input, Pinyin phrases and bidirectional layout | `--codepoints`, `--phrases`, `--bidi` |
| Processes, messaging, loading and SMP | `--process`, `--ipc`, `--programs`, `--smp` |
| Shell, compatibility and packages | `--shell`, `--packages` |
| Automation, networking and audio | `--automation`, `--network`, `--audio` |

Find desktop input and screenshot checks in [desktop_check.py](../../../tools/desktop_check.py), QEMU communication in
[qemu_monitor.py](../../../tools/qemu_monitor.py) and disk checks in [data_disk.py](../../../tools/data_disk.py).
[abi_check.py](../../../tools/abi_check.py) checks ABI compatibility and [toolchain_check.py](../../../tools/toolchain_check.py) covers bootstrap.
See [CI](../../../.github/workflows/build.yml) and the [build and run guide](build-and-run.md) for the full matrix.

