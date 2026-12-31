# Native C compiler and bootstrap

Run these commands in Terminal or the serial console after an ordinary boot.
Use fresh output paths and unused name and release pairs. The first four lines
rebuild the compiler. The rest build and run a sieve with the guest-built compiler.

```text
cc /share/cc.c /data/one.spk self 1
pkg install /data/one.spk
pkg run self /share/cc.c /data/two.spk self 1
pkg check /data/two.spk
pkg run self /share/primes.c /data/p.spk primes 1
pkg install /data/p.spk
pkg run primes 24
pkg run primes 1000 | wc
```

Expect the nine primes from 2 through 23, then `168 168 643`.
`pkg check` verifies loadability. The regression below compares every byte.
To skip rebuilding the compiler run `cc /share/primes.c /data/p.spk primes 1` directly.

## Build a program

```text
echo 'int main(void){puts("hello");return 0;}' > /data/hello.c
cc /data/hello.c /data/hello.spk hello 1
pkg install /data/hello.spk
pkg run hello
```

Alternatively launch `.\run.ps1 --source .\example.c` on the host to supply
a read-only source file at `/share/input.c`. The limit is 128 KiB.
Use `cc SOURCE OUTPUT NAME RELEASE`, preferably under `/data`. Releases run from
1 through 4294967295. Names start with a lowercase ASCII letter and contain
up to 31 lowercase letters, digits, underscores or hyphens. Success returns 0,
diagnostics return 2. The compiler opens a stable input under a volume revision,
then writes and publishes an exclusive temporary file after compilation and
linking. Existing destinations survive failures. Programs have normal user
privileges. Run only builds of trusted sources.

## Rebuild system commands in the guest

`/share/sdk/src` contains the unmodified sources of `cat`, `echo`, `ls`, `pwd`,
`sh`, `upper` and `wc`. Use a separate package identity to keep the original `/bin`
commands available. This example prints `HELLO`.

```text
cc /share/sdk/src/upper.c /data/up.spk up 1
pkg install /data/up.spk
echo hello | pkg run up
```

To rebuild the shell, use a separate package as below. The pipeline should print
`HELLO WORLD`. In the new interactive shell run `cd /data` and `pwd`, then
`exit` to return to the outer shell. This leaves the system shell and desktop intact.

```text
cc /share/sdk/src/sh.c /data/sh.spk sh 1
pkg install /data/sh.spk
pkg run sh -c 'echo hello world | upper'
pkg run sh
```

## Separate compilation and linking

Build the original shell with separate `string.c` and `memory.c` objects.
This example prints `GUEST`.

```text
cc -c /share/sdk/src/sh.c /data/sh.o
cc -c /share/sdk/src/string.c /data/str.o
cc -c /share/sdk/src/memory.c /data/mem.o
cc -o /data/local.spk local 1 /data/sh.o /data/str.o /data/mem.o
pkg install /data/local.spk
pkg run local -c 'echo guest | upper'
```

`cc -c SOURCE OUTPUT.o` allows files without `main`. Use
`cc -o OUTPUT.spk NAME RELEASE INPUT.o ...` with one or more
[object files](../api/runtime-linking.md). The argument limit allows 11 objects
when calling `cc` directly and 9 through `pkg run`. Define the entry point
exactly once. File-local `static` names are independent. Use function declarations
and `extern` object declarations across files. Input definitions take precedence.
Only unresolved SDK functions need runtime jump stubs. One volume revision
covers the link inputs. Existing outputs are preserved.

## Assemble in the guest

`cc -a SOURCE OUTPUT.o [-D SYMBOL]` accepts a subset of
[NASM syntax](https://www.nasm.us/doc/nasm03.html). Link the original memory
routines into the shell as follows. The last command prints `ASSEMBLED`.

```text
cc -a /share/sdk/src/memory.asm /data/copy.o
cc -c /share/sdk/src/sh.c /data/main.o
cc -o /data/ash.spk ash 1 /data/main.o /data/copy.o
pkg install /data/ash.spk
pkg run ash -c 'echo assembled | upper'
```

The [assembler](../../../user/compiler/assembler.c) accepts lowercase instructions,
`bits 64`, `default rel`, `section .text`, `global`, `extern`, local labels and
semicolon comments. One optional `-D` symbol controls
[`%ifdef`, `%ifndef`, `%else` and `%endif`](https://www.nasm.us/doc/nasm05.html).
For example `cc -a /share/sdk/src/runtime.asm /data/sys.o -D SCENE_SHARED`
emits only the syscall entry. Supported operations include register transfers,
base plus displacement addressing, explicit RIP-relative references, integer
arithmetic, shifts, stack operations, conditional branches, calls, string copies
and selected system instructions. The [macro expander](../../../user/compiler/macros.c)
accepts `%macro`, positional arguments, `%+`, `%assign` and `%rep`. Limits are nine
arguments per macro, eight nested calls or repeats, 4096 iterations per block,
a 1 MiB scan budget and 256 KiB of expanded source. Constant expressions allow
parentheses, addition, subtraction and multiplication. Branches start short and
widen as required over at most 64 layout passes. A `dq` in `.rodata` can point
to a code label in the same file. Arbitrary NASM syntax, general data definitions
and scaled indexing remain open. Privileged instructions require kernel mode.

Run `cc -a /share/sdk/src/kernel/context.asm /data/context.o` to assemble the
context switch. The [kernel link](../api/runtime-linking.md) resolves address
tables for exception and interrupt handlers.

## Link statically with the original libc

`cc -static OUTPUT.elf INPUT.o ...` starts at global `_start` in the inputs.
These commands build the shell with its own syscall entry and `errno` from
the original sources in the boot archive.

```text
cc -a /share/sdk/src/runtime.asm /data/start.o
cc -c /share/sdk/src/runtime.c /data/libc.o
cc -c /share/sdk/src/string.c /data/strings.o
cc -c /share/sdk/src/memory.c /data/memc.o
cc -a /share/sdk/src/memory.asm /data/mema.o
cc -c /share/sdk/src/sh.c /data/shell.o
cc -static /data/sh.elf /data/start.o /data/shell.o /data/libc.o /data/strings.o /data/memc.o /data/mema.o
```

`/data/sh.elf` is a static image for a boot archive. Ordinary boots load
static executables only from the read-only archive. Use the package workflow
above to run a new application in the current session.

## Link a kernel in SceneOS

Run `python tools/scenectl.py run --kernel-sdk` or add the same option to
`image`. In Terminal, use `cat /share/sdk/kernel.sh` to inspect the commands
for this build. With all listed output paths free, run
`sh -e < /share/sdk/kernel.sh`. Success prints `Linked SceneOS kernel ELF`
and leaves `/data/kernel.elf` on disk. Boot files stay untouched. A failed
command stops the script and leaves earlier successful objects in place.

The same SDK builds 23 system programs independently. Review the outputs with
`cat /share/sdk/user.sh`, then run these commands. Both scripts can run once on
the same clean disk.

```text
sh -e < /share/sdk/user.sh
mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map
```

The script builds `cc sh mkinit init cat echo ls pwd upper wc abi cpu lspci sleep mkdir rmdir rm mv cp play net netd counter`
with their own startup, system calls, string and memory routines. The copy
command also links `copy.o`. The memory objects use `umem.o` and `umema.o` so
the kernel build can share the disk. See [replacement maps](user-programs.md)
for the mapping from archive names to new ELF files.
The network client links its request and DNS libraries. The daemon links
IPv4, DHCP, request handling, TCP and streams. Counter links the theme,
clipboard and UTF-8 code. The independently compiled user and kernel UTF-8
objects must match byte for byte.

The kernel script assembles seven objects, compiles 72 original C sources and runs
`cc -kernel /data/kernel.elf @/share/sdk/kernel.rsp`. Inspect the 79 ordered
input paths with `cat /share/sdk/kernel.rsp`. All refer to objects just created in `/data`.
The linker accepts a mix of direct
paths and lists under the [input limits](../api/runtime-linking.md).
To try the C steps individually on an empty disk, use these commands.
Free these output paths before running the full script again.

```text
cc -c /share/sdk/src/kernel/boot/limine_boot.c /data/limine.o -ffreestanding
cc -c /share/sdk/src/kernel/ranges.c /data/ranges.o -ffreestanding
cc -c /share/sdk/src/memory.c /data/mem.o -ffreestanding
cc -c /share/sdk/src/kernel/utf8.c /data/utf8.o -ffreestanding
cc -c /share/sdk/src/kernel/framebuffer.c /data/frame.o -ffreestanding
cc -c /share/sdk/src/kernel/acpi.c /data/acpi.o -ffreestanding
cc -c /share/sdk/src/kernel/hpet.c /data/hpet.o -ffreestanding
cc -c /share/sdk/src/kernel/madt.c /data/madt.o -ffreestanding
cc -c /share/sdk/src/kernel/irq.c /data/irqcore.o -ffreestanding
cc -c /share/sdk/src/kernel/key_state.c /data/keys.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_keyboard.c /data/ps2kbd.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_keyboard_protocol.c /data/ps2key.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_controller.c /data/i8042.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_mouse.c /data/ps2mse.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_mouse_protocol.c /data/ps2ptr.o -ffreestanding
cc -c /share/sdk/src/kernel/timer.c /data/pit.o -ffreestanding
cc -c /share/sdk/src/kernel/serial.c /data/serial.o -ffreestanding
cc -c /share/sdk/src/kernel/log.c /data/log.o -ffreestanding
cc -c /share/sdk/src/kernel/console.c /data/console.o -ffreestanding
cc -c /share/sdk/src/kernel/tsc.c /data/tsc.o -ffreestanding
cc -c /share/sdk/src/kernel/clock.c /data/clock.o -ffreestanding
cc -c /share/sdk/src/kernel/local_timer.c /data/lapic.o -ffreestanding
cc -c /share/sdk/src/kernel/timer_queue.c /data/timers.o -ffreestanding
cc -c /share/sdk/src/kernel/guard.c /data/guard.o -ffreestanding
cc -c /share/sdk/src/kernel/slab.c /data/slab.o -ffreestanding
cc -c /share/sdk/src/kernel/heap.c /data/heap.o -ffreestanding
cc -c /share/sdk/src/kernel/input.c /data/input.o -ffreestanding
cc -c /share/sdk/src/kernel/initramfs.c /data/newc.o -ffreestanding
cc -c /share/sdk/src/kernel/text_input.c /data/textkey.o -ffreestanding
cc -c /share/sdk/src/kernel/elf.c /data/loader.o -ffreestanding
cc -c /share/sdk/src/kernel/regions.c /data/regions.o -ffreestanding
cc -c /share/sdk/src/kernel/physical.c /data/physical.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/paging.c /data/paging.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/smp.c /data/smp.o -ffreestanding
cc -c /share/sdk/src/kernel/core/parallel.c /data/parallel.o -ffreestanding
cc -c /share/sdk/src/kernel/core/thread.c /data/thread.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/context.c /data/ctxcore.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/exceptions.c /data/idt.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/interrupts.c /data/ints.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/descriptors.c /data/gdt.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/apic.c /data/apic.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/pci.c /data/pcicfg.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/pci.c /data/pci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/pci_driver.c /data/pcidrv.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/ata.c /data/ata.o -ffreestanding
cc -c /share/sdk/src/kernel/core/block.c /data/block.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_pci.c /data/vpci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_block.c /data/vblk.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/ahci.c /data/ahci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_rng.c /data/vrng.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_net.c /data/vnet.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/e1000.c /data/e1000.o -ffreestanding
cc -c /share/sdk/src/kernel/core/nic.c /data/nic.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/hda.c /data/hda.o -ffreestanding
cc -c /share/sdk/src/kernel/core/audio.c /data/audio.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/input/usb_hid.c /data/usbhid.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/usb.c /data/usb.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/xhci.c /data/xhci.o -ffreestanding
cc -c /share/sdk/src/text/keymap.c /data/keymap.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virgl.c /data/virgl.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_gpu.c /data/vgpu.o -ffreestanding
cc -c /share/sdk/src/kernel/graphics/display.c /data/display.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat_name.c /data/fatname.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat_transaction.c /data/fattx.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat32.c /data/fat32.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/vfs.c /data/vfs.o -ffreestanding
cc -c /share/sdk/src/kernel/core/ipc.c /data/ipc.o -ffreestanding
cc -c /share/sdk/src/kernel/core/request.c /data/request.o -ffreestanding
cc -c /share/sdk/src/kernel/core/process.c /data/process.o -ffreestanding
cc -c /share/sdk/src/kernel/core/syscall.c /data/syscall.o -ffreestanding
cc -c /share/sdk/src/kernel/core/program.c /data/program.o -ffreestanding
cc -c /share/sdk/src/kernel/main.c /data/kmain.o -ffreestanding
```

This mode skips implicit user headers. Angle brackets first search
`/share/sdk/kernel/include/` and then the public SDK. The script uses the
original `scene/boot.h`, `scene/memory.h`, `scene/utf8.h`, `scene/framebuffer.h`,
`scene/physical.h`, `scene/paging.h`, `scene/irq.h`, `scene/arch.h`, `scene/clock.h` and `scene/process.h`.
`irqcore.o` contains the C registry and `irq.o` the interrupt entry assembly.
Private headers such as `"acpi.h"`, `"apic.h"` and `"regions.h"` use quoted includes.
The filesystem uses the same `casefold.h`, `scene/fat32.h`, `scene/vfs.h` and two private FAT headers.
After `-ffreestanding`, each `-D SYMBOL` defines an identifier as 1. Up to five pairs
fit in the 16 arguments. Duplicate definitions, explicit values and other options
are rejected. Normal kernels omit test macros. With `--lapic-scheduler`, the script
adds `-D SCENEOS_USE_LAPIC_SCHEDULER` when compiling `main.c`. The SDK includes the original
[Limine adapter](../../../kernel/src/boot/limine_boot.c) and [protocol header](../../../third_party/limine/limine.h).
The normal script uses no host-built objects or archives. For System V `ar` inputs the
[native linker](../../../user/compiler/kernel.c) includes every member and
records section layouts and global definitions in the first pass. It copies
bytes and resolves relocations from the same input snapshots in the second.
It follows the [kernel script's layout](../../../kernel/linker/x86_64.ld),
preserves constant order and omits debug data and the section directory.
See [linker limits](../api/runtime-linking.md). The kernel source kit is optional and absent from a default boot.

## Language and linkage limits

- Compile each file independently. The program entry is `int main(void)` or `int main(int argc, char **argv)`.
  Named declarations and definitions, recursion, up to twelve integer, pointer or structure
  parameters, block scope, zero-initialized globals, one- and two-dimensional
  arrays and local scalar initializers are available. Arrays accept nested lists
  with zero-filled tails. The outer length may be inferred. A parameter of type
  `int a[][3]` advances by 12 bytes per row. Both `sizeof(a[0])` and
  `sizeof(*a)` yield 12. The inner bound must be constant. Each source file
  supports up to 256 distinct row types. File-scope integers accept constant
  expressions. Values truncate to the object width and booleans normalize to zero
  or one. Fixed-length arrays and structures accept nested lists and named member
  initializers. Omitted data and padding are zeroed. Initialized `static const`
  objects use read-only storage. Freestanding C can export constant records or arrays
  with callback fields initialized by a declared function of matching type, its address
  or zero. File-scope object pointers accept zero. Freestanding code can also
  initialize an eight-byte-aligned pointer slot with `&name` for a declared
  non-array, non-TLS object of matching type. Records with flexible arrays
  and TLS still lack explicit file-scope initializers. Bounds accept integers,
  parentheses, `sizeof` and `+ - * / % << >> & | ^` with shifts from 0 through
  31 and intermediate values from 0 through
  2147483647. Bounds must be 1 through 8388608 elements and fit in storage.
- By default the [preprocessor](../../../user/compiler/preprocess.c) includes
  the actual `scene.h` and `string.h` from `/share/sdk/include`. Include `errno.h`
  when needed. By default angle brackets search only this tree. Object macros, `#undef`,
  `#ifdef`, `#ifndef`, `#if defined(NAME)`, `#if !defined(NAME)`, `#elif defined(NAME)`, `#else` and `#endif` work. Fixed-width integers, `uintptr_t`
  and `size_t` are built in. C diagnostics use `cc path:line  reason`.
  `#if` and `#elif` combine `defined` and negated `defined` tests using `&&` and `||`, with `&&` binding first.
  The compiler predefines `__x86_64__` as 1. It skips conditions inside inactive groups and later `#elif`
  conditions after a match, while still tracking nesting.
- With `-ffreestanding`, a file-scope static object can start with `__attribute__((used, section(".data.extra")))`.
  The compiler keeps each named object even if `used` is omitted. See [runtime linking](../api/runtime-linking.md)
  for section names, storage and relocation limits.
  User links report malformed objects by path and whole-program errors as `cc link`.
  Each file may occupy up to 128 KiB. Raw input, including headers and predefined
  macro values, must stay under 256 KiB. Expanded source may occupy up to 256 KiB.
- C splices a backslash immediately followed by LF or CRLF before expansion. The raw
  byte budget and subsequent line numbers are preserved. Function-like macros accept
  one to twelve named parameters on a logical line. Arguments support nested
  parentheses, forwarding and reordering. Commas in character and string
  literals do not split arguments. Empty arguments, comments in arguments, variadic
  parameters, stringification and token pasting are unsupported.
- `#include "sub/local.h"` resolves relative to the file containing the directive.
  Returning from an include restores the outer directory. Paths permit letters,
  digits, underscores, dots and forward slashes in up to 96 bytes. Absolute
  paths, empty components and a standalone dot are rejected. Consecutive dots
  are allowed only in leading `../` components of freestanding quoted includes.
  Both includer and result must stay inside the read-only `/share/sdk/src/` tree.
  For example, the page table source includes `"../../memory/guard.h"`.
  The nesting limit is 12 including the entry file. Private declarations grant
  no runtime imports.
- The compiler accepts `volatile`, `_Bool` and three macros from `<stdbool.h>`.
  `<stdint.h>` supplies `UINT8_MAX`, `UINT16_MAX`, `UINT32_MAX`, `UINT64_MAX` and `UINTPTR_MAX`.
  The mixer uses `INT16_MIN` and `INT16_MAX` from the same header. Both have type `int`.
  The network service uses `INT32_MAX` for handles and sequence wrap.
  Both `INT32_MIN` and `INT32_MAX` have type `int`.
  `UINT8_C`, `UINT16_C`, `UINT32_C` and `UINT64_C` accept one unsuffixed decimal or hexadecimal
  integer token. The first two yield a promoted `int` on this target.
  Integer suffixes include `U`, `L` and `LL`. An unsigned marker can precede or
  follow the length, as in `2ULL` or `7llu`. Both Ls must have the same case.
  This AMD64 target uses 64 bits for both `long` and `long long`. Named
  file-scope enums support sequential and explicit values from 0 through
  2147483647 using the arithmetic subset for array bounds. Bounds may use enumerators.
- Signed and unsigned 8, 16, 32 and 64-bit integers, decimal, octal and hex numbers,
  character and string literals, pointers, same-type pointer differences,
  casts, `sizeof(type or expression)`,
  prefix and postfix updates, compound assignments including `<<=` and `>>=`, short-circuit and conditional
  expressions are supported. Control flow includes `if/else`, `while`, `do/while`,
  `for`, `break`, `continue` and `return`. Named structures, nested members,
  named and anonymous unions, `long long`, `_Alignof(type)` and
  `_Static_assert(constant expression, "message")` are available. Assertions
  and integer initializers use signed or unsigned 32/64-bit target arithmetic,
  shifts, bitwise operations, comparisons and logic. Unsigned arithmetic wraps.
  Explicit integer casts truncate and extend to the specified width before
  integer promotion. A cast to `_Bool` tests for a nonzero value. For example,
  `(uint16_t)-1 + 1` yields 65536 and `(uint32_t)-1 + 1` yields zero.
  Pointer, record and void casts are invalid in integer constant expressions.
  Signed overflow, negative or out-of-width shifts and zero divisors fail.
  Both logical operands must be valid. Bounds and enums retain the limits above.
  Conditional expressions may select between two records of the same type.
  A union can back a flexible header with a byte array, as in the
  [MCFG test](../../../kernel/src/arch/x86_64/pci.c). A single `{0}` works for a nested first member.
- File-scope `typedef` and function pointers support indirect calls through
  parameters, variables and record fields. Declare prototypes before use.
  Direct and indirect calls accept up to twelve explicit arguments. Fixed-size
  structures can be [passed and returned by value](../api/runtime-linking.md).
  A structure that cannot fit in the available registers goes entirely on the stack.
  Pass structures with flexible arrays by pointer.
- Local structures support positional and designated initializers, nested
  braces, same-type assignment and block-scope compound literals. A nested
  designator such as `.backlog.capacity = n` requires a new designator for the
  next item. Omitted fields start at zero. A flexible array must follow other fields at the
  end of a record. Its elements do not contribute to the record size.
  Members and file-scope object definitions accept `_Alignas` up to 16 bytes.
  TLS alignment remains limited to eight. Built-in `offsetof` accepts a complete
  structure and a member path with optional nested fields separated by dots.
  Braced array lists accept `[constant index] = value`. The next item follows that
  index. The highest index determines an inferred length. Gaps are zero-filled.
- Writable block-scope `static` objects persist across calls. They start at zero
  or use constant initializers. Distinct declarations in separate scopes retain
  separate storage even with the same name. Supported types include scalars,
  records, fixed arrays and arrays whose length follows from the initializer.
- Local and file-scope arrays infer lengths from braced initializers. Local
  `static const` integer and enum arrays use aligned read-only storage.
  With a fixed length and no initializer, every element is zero.
  Byte arrays also accept strings. The compiler accepts anonymous structures
  and enums, comma-separated declarations, `static inline` and `static _Noreturn`
  functions, and comma-separated expressions in the iteration part of a `for` loop.
- Adjacent string literals concatenate. Local, file-scope and member byte arrays
  preserve embedded zeros. An inferred length includes the final zero. A fixed array
  may omit just that terminator, and any remaining space is zero-filled. Anonymous
  block enums can use `sizeof`. Local objects can hide outer enumerators. Static
  assertions also work inside blocks.
- Freestanding code accepts `__asm__ volatile` for operand-free `int3`, `pause`, `inb/inw/inl` and
  `outb/outw/outl`. The `Nd` port operand uses DX and the data operand uses
  AL, AX or EAX. It also supports the kernel's
  [cpuid](../../../kernel/src/arch/x86_64/cpuid.h) and fenced
  [rdtsc](../../../kernel/src/arch/x86_64/tsc.c) templates, and
  [integer, boolean and callback pointer atomics](../api/runtime-linking.md).
  [Descriptor setup](../../../kernel/src/arch/x86_64/descriptors.c) uses two-dimensional
  arrays for secondary CPU stacks and four ISTs per CPU. [APIC code](../../../kernel/src/arch/x86_64/apic.c)
  checks processor features with a read-write EAX operand to `cpuid` and accesses
  the APIC base register with fixed `rdmsr` and `wrmsr` templates.
  [SMP startup](../../../kernel/src/arch/x86_64/smp.c) uses `sfence` with a `memory` clobber.
  [Page table management](../../../kernel/src/arch/x86_64/paging.c) uses
  64-bit CR3 reads, writes and `invlpg`. [Context initialization](../../../kernel/src/arch/x86_64/context.c)
  reads CR0 and CR4. A single template writes both registers, executes `fninit`
  and runs `fxrstor64`. The C object is `ctxcore.o` and the stack switch assembly
  is `context.o`. Privileged instructions run only in kernel mode.
  [Exception dispatch](../../../kernel/src/arch/x86_64/exceptions.c) reads fault addresses from CR2.
  [Interrupt dispatch](../../../kernel/src/arch/x86_64/interrupts.c) uses `sti`, `cli` and RFLAGS templates.
  The compiler imports the read-only assembly entry tables as data and individual stubs as functions.
  Other templates and constraints fail compilation.
- Function-local labels can share names with ordinary local variables and precede
  a statement. Up to 4096 forward or backward `goto` statements are allowed per function.
  Duplicate labels fail immediately. At function end, undefined labels report the
  original reference location.
- Braced `switch` statements support top-level labels in the body, fallthrough,
  nesting, `break` and `continue` into an enclosing loop. Case constants use
  the array bound expression subset and may have a leading minus sign.
- File-scope zero-initialized `_Thread_local` supports a leading `static` or
  `extern`. The linker combines per-file blocks using the
  [local-exec model](../api/runtime-linking.md). `__builtin_trap()` emits UD2
  on the unexpected return path in `_Exit`.
- In package mode SDK prototypes supply imports from system `scene-c@1`, including `puts`,
  `write_all`, `memcpy` and `scene_call`. Follow the actual
  [runtime declarations](../../../user/include/scene.h). Type checking is partial
  and `const` is unenforced. The user stack is 64 KiB. Runtime recursion,
  pointers and array bounds are unchecked.
- Parsing depth is limited to 56, function frames to 32 KiB, zero-filled globals
  to 12 MiB, initialized data to 128 KiB and machine code to 1 MiB.
  Full preprocessing, general address constants, floating point and
  independent rebuilds of the kernel and boot media remain open.

## Bootstrap acceptance

Host Clang builds the seed from [cc.c](../../../user/programs/cc.c). The boot
archive keeps that same entry at `/share/cc.c` with 11 original files in
`/share/compiler/`. Both compilers follow its includes. The guest checks per-file
and translation unit limits independently. The guest emits AMD64 instructions, PC-relative references,
[ELF64 PIEs and packages](../api/runtime-linking.md) directly. This requires
neither a compiler service nor writable executable mappings. The
[package manager](packages.md) starts installed programs.

`python tools/scenectl.py smoke --toolchain --virtio-disk --timeout 600` compares
two compiler generations and two sieve builds byte for byte on an isolated
test volume. It checks installation, arguments, exit status, recursion, pipes,
new guest source, 29 invalid C inputs and publication conflicts. The guest-built
compiler rebuilds six commands and the shell. Checks use `-c` and stdin for
quoting, pipelines, appends, working directory inheritance, exit codes and
`exit`. They also cover repeated pipe redirection, errno,
actual ABI layout and directory markers. The host reads the
journal, directory tree and both FATs, repacks generated ELF files, compares
every output and installed copy and prints SHA-256 hashes. Ordinary `--console`
also compiles separate files, links, installs and pipes output without a test-specific init.

The compiler's own object must relink to the exact directly emitted package.
The shell links two guest-built C library objects with `memcpy` and `memset`
from the [system memory routines](../../../common/arch/x86_64/memory.asm)
assembled by the guest. Substituting host NASM's memory object must give an
identical package. A second program uses the guest-assembled `scene_raw_call`
to read its process ID. Eighteen invalid assembly inputs must fail before publication.
Compare machine code, visible symbols, calls and tables against NASM for both
runtime variants and all seven normal kernel units (`memory`, `halt`, `descriptors`,
`user`, `context`, `exceptions` and `interrupts`). Check that the 32 exception,
16 IRQ and 32 MSI entries each resolve to the same code offset.
Tests check duplicate file-local names, shared globals,
missing and duplicate definitions, malformed objects and publication conflicts.
Reverse the object order between the PIE and static links. Check writable bytes,
section alignment and padding independently. Run both programs to verify updates
across files, same-named private variables and TLS.
The host independently checks the objects and final imports, then links the guest
compiler, shell and cross-file program as both PIE and static ELF with LLVM LLD.

The host replaces all seven assembly objects in CMake's ordered
`kernel/kernel-inputs.txt` with guest output. LLD combines them with Clang's
C objects and the original linker script to produce `bin/scene-kernel-rebuilt.elf`.
The entry point, four load headers and all loaded bytes must match the normal
kernel, including Limine requests, permissions and zero-fill ranges. Boot that
kernel with a fresh disk and a temporary archive containing the four checked
guest-linked static programs. Over COM1, run the cross-file TLS program and
pipelines, then rebuild the static compiler, shell, `mkinit` and seven assembly
objects. Both generations must match byte for byte. Two inputs over 68 KiB
each test nested includes and lookup of same-named files. Check paths and
line numbers in diagnostics, private imports and invalid paths. Run the kernel script
and check 12 rejected links covering truncated archives, missing entry,
duplicate and missing symbols, section permissions, relocation types, symbol
indices, spans, overlap, overflow and pre-existing output. Check that existing
contents survive and no failed output or temporary file remains.

Link the five hardware-independent C objects and `memory.o` into a
[process](../../../user/compiler/tests/spans.c) to check unordered adjacent
ranges, gaps, non-firmware overlaps, half-open bounds, address overflow,
incomplete maps and copies overlapping in both directions. Check four-byte
UTF-8, malformed and truncated sequences, framebuffer pitch, colors and bounds.
Use unaligned RSDT and XSDT data to verify lookup, checksum failures,
out-of-range addresses and truncation. Link the same MADT, IRQ and memory
objects into the [routing test](../../../user/compiler/tests/routes.c).
Check LAPIC, x2APIC, dual I/O APICs, overrides, an address above 4 GiB and
15 individually damaged entries. Control interrupt masking to verify failed
registration rollback, indirect dispatch, detach and state restoration.
Link keyboard state and both protocol objects with a Clang-built
[peer](../../../user/compiler/tests/devices.c). Check structure arguments and returns,
twelve mixed-width arguments, stack alignment, hidden result pointers and
nested calls in both directions. When a two-register structure spills, the
next scalar still uses the free register. Reject a truncated Clang constant
pool. Check Pause, repeated keys, LED retry, mouse negotiation,
overflow rejection and horizontal scroll. Link the kernel's `tsc.o` into the
[timing test](../../../user/compiler/tests/timing.c). Check CPUID, counter reads,
byte-sized boolean exchanges with adjacent sentinels, 8/16/32/64-bit integer atomics,
compare failure writeback, add and subtract wraparound, atomic OR and bit scans
at both widths. Check priority tables, clock corrections, saturation and timer rounding.
Check sparse matrices, row pointers passed through callbacks, alignment and
single evaluation of the `+a` output address.
Check union layout, evaluation of just the selected branch and the independence
of the returned record. Check single-zero initializers for arrays of records and rows,
all six fence orders and the neighbors of failed 8- and 16-bit compare operands.
Verify 251 compiler diagnostics and eight list failures. Separately compile 16 named sections
and reject a seventeenth. Exercise callback publication with release and acquire, invoke the
callback and clear it with a sequentially consistent store.
Inspect symbols and relocations in all 72 C objects, firmware signatures, read-only
TLS address and alignment, and zero-filled data. Later boots check monotonic progress,
PCI ECAM, MADT discovery, IRQ registration and all requested CPUs online.
For a second link combine multiple lists and direct paths. Include the
[sparse callback table](../../../user/compiler/tests/callbacks.c) and enough empty objects
for 128 inputs. Check sparse writable pointers, a function imported only by the table, a local
function and empty slots. Verify that replacing an address with zero removes its relocation.
Account for alignment padding even for empty sections.
Check that interleaved declarations in two named sections preserve section indices,
alignment, padding and target addresses. Package guest-built `desc.o` and `context.o` into
a test archive and require the relinked kernel to match the regular kernel byte for byte.
For each complete input sequence use
LLD `-O0` to disable constant merging. Remove only
the reference section directory fields and the bytes after the last load.
Every remaining byte must match the guest output.

The guest-built [`mkinit`](user-programs.md) reads a map to replace 23 static
programs. The host reconstructs instructions from symbols and relocations,
checks all bytes including padding, literals, data and TLS offsets, and links
with LLD independently. Network, audio, file, shell and package tests each use
a separate guest-built `init`. Check CMake macros and launch paths. Only the
four network test boots replace `/bin/netd` with the build using `tnetd.o`.
It replies to the test init's `STOP` request and exits so the kernel can reclaim
the NIC. Reject that literal and its `memcmp` and `request_reply` calls in the
ordinary object. COM1 covers Chinese paths, collisions, moves and removal.
Check 20 existing rejections, 20 invalid maps and a mixed argument form.
Require a UTF-8 path with spaces to give the same archive as a direct pair.
Check all 512 replacements in an exact 64 KiB map. The second boot also
repacks the full SDK from a reverse-ordered list with 512 files, 256 implicit
directories and 126-byte paths. When fewer file slots than directories remain,
nested test paths fill both limits. `/data/full.cpi` must match that boot's
archive exactly. The default runtime list omits optional kernel and user build inputs
and test data from `/data/boot.cpi`. This runtime archive
must match the independently generated host reference byte for byte.
Compile HID and keymap sources separately with Clang without optimization. Reorder
the nine named arrays into guest order and compare all 4,620 bytes, including empty
entries, modifier keys, keypad navigation and composed letters.
Compare all 700 bytes of the four VirGL shaders, padding and six triangle indices.
Check 3377 bytes across 210 Unicode folding records, the replacement character
and 13 long-name offsets in the FAT name decoder.
Build the normal entry and 17 variants from the same [main.c](../../../kernel/src/main.c).
Boot two runs `sh -e < /share/variants.sh` for 34 test objects in total. Preprocess
each entry with Clang to compare calls and diagnostic strings. Check three timer
markers, the breakpoint instruction in the exception build and the size and offset
of `boot_info`. Compile the adapter independently with Clang. Check flags, alignment and
all 480 bytes of the three Limine sections, offsets and lengths of 11 local objects, and
the store of the extra argument before publishing the secondary CPU entry point.
After linking 128 objects, replace the final empty object with an
archive of two members to test the separate limit on expanded members.
For boots three through forty, LLD links the guest C and assembly objects with
the original kernel tests. Keep test files with the same basenames as production
sources. Check reservations, bitmap placement, aligned allocation, fragmentation,
exhaustion and recovery. Boot four checks shared kernel branches, rollback,
cross-page copies and preemption across private roots. The guest compiler builds
`paging.c` with `-D SCENEOS_SPACE_SELF_TEST` and `-D SCENEOS_PROGRAM_SELF_TEST`
for the address space and program tests respectively. Only these objects have
allocation failure injection. Other boots use the ordinary page table object.
Only the SMP test uses `thrsmp.o`, built with `-D SCENEOS_SMP_SELF_TEST` to
exercise wakeup and cancellation before a waiting thread switches stacks.
Check slab reclamation, rotation and stack recovery for 96 workers, weighted
and deferred preemption, timer growth and cancellation. Check concurrent
allocation, remote TLB invalidation and migration with at least four CPUs.
Exercise archive capacity and rollback, input wakeups and subscriptions, and PS/2 text. The program test
adds `/bin/lifecycle` to the boot archive. Build `progtest.o` with the same program
test macro as the paging object. Check all 16 arguments, overlong strings and
unreadable addresses. Both error paths use `goto done` to release the copied arguments.
Network, audio, file and shell tests compile `program.c` with their own test macro
and `SCENEOS_CHECK_PROGRAM_SLABS` to retain the exit checks.
The guest-built ELF loader and private region manager handle TLS guards,
legacy binaries, allocation rollback, image collisions and anonymous page isolation.
The process test checks the 512-byte starting image and the isolation of x87, MMX,
XMM0 through XMM15, FS bases and GS selectors. Use [hardware acceleration](build-and-run.md)
to require both SIMD exceptions.
The breakpoint test builds `idtist.o` with `-D SCENEOS_EXCEPTION_SELF_TEST` and checks
vector 3 on IST4. With the ordinary `idt.o`, check addresses, access and privilege
for a kernel page fault and a thread guard fault. Build `intspic.o` with
`-D SCENEOS_FORCE_PIC` to check preemption and input wakeups with the PIC and PIT.
Test periodic and one-shot delivery, draining and PIT recovery with eight CPU slots.
Build `pcitest.o` with `-D SCENEOS_PCI_SELF_TEST` to enumerate via both ECAM and
CF8/CFC. Check the functions and assigned BARs reported by QMP, then compare
the complete inventories from both access paths line by line. Check MSI-X ownership and
restoration, DMA rollback, xHCI removal and restart. Build `blktest.o` with
`-D SCENEOS_BLOCK_SELF_TEST` for the ATA, virtio-blk and AHCI boots. Test queues,
slow writes, cancellation, flushing and readback on disposable media and compare
the entire disk. The guest compiles all three drivers and the block service.
After checking MSI-X for virtio-blk and MSI for AHCI, repeat both tests with
`intspic.o` and CF8/CFC. Require polling with zero completion interrupts, only
the boot CPU servicing queues and recovery after injected errors.
Exercise virtio-net and e1000 with an isolated Ethernet peer over ECAM and again with
the PIC and CF8/CFC. Check interrupts and polling, short entropy reads, DHCP renewal
and reacquisition, DNS, UDP, TCP retransmission and half-close, shell pipelines,
the FAT32 request and response and DMA release.
Compile `audtest.o` with `-D SCENEOS_AUDIO_SELF_TEST`. Capture 48 kHz stereo output
with MSI and again with PIC polling. Check saturation of concurrent streams, gain,
mono and stereo resampling, partial drain, idle restart and queue reclamation.
Ordinary boots use `audio.o` without the test instrumentation.
Boot 32 uses `intspic.o`, CF8/CFC, a USB keyboard and a relative mouse. Disable
i8042, unplug and reconnect each device separately and require zero MSI-X interrupts
on all three announcements.
Boot 33 tests the 2D virtio-gpu desktop with the same PIC and PCI ports, using
PS/2 input and checking full scanout restoration after reset.
Boots 34 and 35 use `vfiles.o` on the same test disk. Simulate a partial home write
during a multi-batch release. Replay four sectors and finish releasing 14 clusters
on reboot. Check long names, aliases, directory revisions and both FAT copies.
Boot 36 uses `vshell.o` for shared offsets, concurrent pipes, shell redirection and
cleanup. The two VFS variants define `SCENEOS_FILES_SELF_TEST` and
`SCENEOS_SHELL_SELF_TEST` respectively. At least two CPUs must participate in I/O.
Boot 37 uses `ipctest.o` to check all eight CPUs (mask 255), eight blocked senders,
FIFO order, deadlines, revocation and receiver exit. Boot 38 forces PIC and removes
HPET. Require TSC fallback and a single CPU (mask 1). Boots 39 and 40 use `progslab.o`
with just `SCENEOS_CHECK_PROGRAM_SLABS` for package installation, private runtimes
and rejected upgrades. Interrupt a version switch, reboot, replay two sectors and
verify history and rollback.
Boots 41 through 47 reuse the guest's `bin/scene-kernel-native.elf` and
`bin/initramfs-native.cpio`. Remove the Q35 HPET and check the TSC frequency
against the PIT measurement. Restore HPET and check for a stable clock.
Both boots test COM1 IRQ4 input, pipes and shell respawn. Boots 43 and 44 use
virtio-net and e1000 on restricted QEMU user networks. Verify the lease, loopback
TCP request and half-close, a piped response and FAT32 readback. Then exercise
windows, Counter, Terminal, pinyin and Chinese FAT32 paths with PS/2 and USB input
separately. Boot 47 adds USB and virtio-gpu, requiring MSI-X on initial display and
after reset. On a host with OpenGL, add `--toolchain-virgl` to `--toolchain` for two
more boots with the same kernel and archive. Exercise eight previews during reset
and verify firmware display fallback on renderer loss.
The guest builds all ordinary kernel objects from source. The initial toolchain, some
user programs, test harnesses and outer boot media still depend on the host.
