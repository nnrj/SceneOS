# Runtime linking and dependency policy

SceneOS supports both self-contained applications and shared runtimes. Dynamic
dependencies are an optimization, not a mandatory distribution model.

Default search order:

1. fully bound path or identity in the application manifest;
2. private application `lib/`;
3. application-private side-by-side version store;
4. user shared libraries;
5. system shared libraries.

The current working directory and arbitrary `PATH` entries are excluded from
the default library search path. Runtime loading never downloads dependencies
or solves broad version ranges opportunistically.

Public library identities include an ABI major version, such as `scene-ui@1`.
Incompatible majors can coexist, and installation transactions must support
rollback. Applications may link statically or carry private libraries; system
updates must not overwrite private dependencies.

## x86-64 dynamic startup ABI v1

This is a pre-stable implementation contract. Static ET_EXEC retains its stack,
entry and TLS. System programs stay within the immutable `/bin` and `/share`
archive. `pkg run` uses the search order above.

- Little-endian ELF64 ET_DYN main programs have one PT_INTERP specifying
  `/bin/ld-scene` exactly. The kernel launches this static interpreter from
  the read-only archive with the original process identity, parent, arguments
  and streams. It reopens the program and loads, relocates and invokes it in
  the same address space.
- The entry follows AMD64 System V C calling conventions with signature
  `int entry(int argc, char **argv)`. Normal return runs finalizers and
  passes the status to `_Exit`. Interpreter failures exit 126 before application
  entry. Direct `_Exit` or process faults skip remaining finalizers.
- DT_NEEDED and exact DT_SONAME identify an ASCII library name followed by
  @ and a positive major version. Use the SysV DT_HASH symbol count, the
  string table and 24-byte ELF64 symbols. Resolve in breadth-first order
  starting with the executable. Bind RELA types 64, GLOB_DAT, JUMP_SLOT,
  RELATIVE, DTPMOD64, DTPOFF64 and TPOFF64 eagerly. Reject text relocations,
  executable stacks, unknown relocation types and missing strong symbols.
- Each module occupies its own guarded region. Writable non-executable staging
  transitions to read-only or read-execute according to the segment. GNU RELRO
  pages become read-only. Only the kernel-selected archive interpreter and
  `/bin/pkg` have call 50. Both drop it permanently before application code.
- Main program TLS uses Variant II static layout. Libraries use general dynamic
  TLS with one-based module IDs. `__tls_get_addr` takes a pair of 64-bit words
  containing module ID and module offset. Each single-threaded process has
  independent TLS. Future threads will need separate blocks.
- `LINK(mode, base, length, 0, 0, 0)` mode 1 seals private RW/NX anonymous
  pages read-only and mode 2 seals them read-execute. Require a page-aligned
  address and nonzero page multiple within one allocation. Mode 0 with zero
  arguments drops access permanently. Return 0 on success, -22 for invalid
  arguments and -13 for previously sealed pages, ordinary apps, static
  programs or a directly launched interpreter.
- Limit the initial scope to 16 modules including the executable, 32 program
  headers and 4096 dynamic symbols per image, 16384 entries per RELA table.
  Each image consumes one [anonymous region](process.md). TLS including
  padding fits in 64 KiB. Identities fit in 63 bytes with ASCII letters, digits,
  hyphens and underscores before @. Load each identity once. Constructors run
  dependency-first in depth-first order, ignoring back edges in cycles.
  Finalization reverses this order. Runtime loading or unloading, symbol
  versions, lazy binding and physical sharing between processes remain open.
- References include [ELF program headers](https://gabi.xinuos.com/elf/07-pheader.html),
  [dynamic linking](https://gabi.xinuos.com/elf/08-dynamic.html),
  [AMD64 relocations](https://www.cs.dartmouth.edu/sergey/cs258/ABI/x86-64-abi.pdf#page=72)
  and [ELF TLS](https://www.akkadia.org/drepper/tls.pdf).

## Native compiler output

[cc](../development/native-compiler.md) emits seven program headers per PIE plus
an optional `PT_TLS`. Linked images omit the section table. The entry is `main`. The header, dynamic symbols, single-bucket
SysV hash, relocations and strings are read-only. Code uses RIP-relative
addressing. RELRO seals the dynamic table and GOT in the first writable page
after binding. Initialized data follows RELRO, padded to a page boundary,
then zero-filled globals. The package pins the system
`scene-c@1` and resolves functions with GLOB_DAT. Calls used only inside
`sizeof` emit no code, relocations or new imports.

Static mode (`cc -static`) emits ET_EXEC at `0x400000`. The
[kernel](../../../kernel/src/core/elf.c) starts programs from the boot archive
at global `_start`. Headers and constants are read-only, code is executable,
globals occupy separate writable pages and the stack is non-executable.
All references must resolve within the input objects.
The bootstrap SDK links startup, program objects, system calls, strings and
both memory implementations in order. Verification aligns the input sections,
recomputes PC32, PLT32 and TPOFF32, then checks code, data, padding and segment
permissions. The [replacement map](../development/user-programs.md) selects
archive files. Each executable still undergoes ELF validation at load time.
For example, the initial UDP port 49152 in `netd` resides in the writable
segment. Three PC32 references to the local object `ephemeral` must resolve
to the same address. Zero-initialized connection state starts on a new page.

### Guest object files

`cc -c` and `cc -a` produce little-endian ELF64 AMD64 ET_REL. The [linker](../../../user/compiler/object.c)
checks section headers, file spans, symbol names and binding groups, relocation
sites and targets. Each file is limited to 2560 KiB, 64 sections and 4097 symbols
including null entries. It combines executable `.text`, read-only `.rodata`,
initialized writable `.data` and zero-filled `.bss` with alignments up to 4096.
The compiler emits little-endian integers, members at their declared offsets
and arrays with consecutive elements. Alignment for `.data` is at least eight
bytes, rising to 16 for records that require it. Initialized file-scope
`static const` objects occupy `.rodata` with the strictest object alignment.
User links allow 128 KiB per pool including inter-object padding and use
RIP-relative references. Mergeable `.rodata.cst4`, `.rodata.cst8`, `.rodata.cst16`
and `.rodata.cst32` sections must contain whole entries of the named size.
The linker preserves their order and offsets.
Zero-filled `.tbss` allows alignment
up to 8. The linker accepts section and file-local
symbols, global functions and objects and untyped NASM code definitions.
For kernel entry tables the assembler can also produce `.rela.rodata`. Each
eight-byte `dq` uses `R_X86_64_64` with a zero addend and a code label in the
same file. Freestanding C uses this section for read-only callbacks as well.
Slots must be eight-byte aligned. The writer sorts entries by actual offset in
`.rodata`, preserving preceding strings and padding. Each nonzero entry refers
to a local or external function with a matching prototype. Null entries need
no relocation. The same object may contain `.data`. The guest `cc -kernel`
resolves these addresses at static link time.
Freestanding address initializers use the same absolute 64-bit relocation.
For writable slots, `.rela.data` references the symbol table and `.data`.
The writer orders slots separately in each section and drops an earlier
relocation when a later initializer sets the slot to zero.
In the [VFS](../../../kernel/src/fs/vfs.c), `serial_input` at writable offset
224 initially points to `console_in` at 32. The serial recovery path can
replace that pointer at runtime.

Quoted C includes resolve relative to the current source. Their declarations
grant no runtime imports. Only public SDK system headers grant imports in
hosted mode. Diagnostics report `path:line` in the original input.
[Bootstrap tests](../development/native-compiler.md) cover nested relative
includes and private declarations.

`cc -c SOURCE OUTPUT.o -ffreestanding` emits an AMD64 relocatable ELF object.
Append up to five `-D SYMBOL` pairs to define identifiers as 1. Repeated names,
explicit values and other options fail. The assembler `cc -a` still accepts at
most one pair. Freestanding sources can use
leading `../` components in quoted includes only inside `/share/sdk/src/`.
It requires explicit includes and keeps unresolved functions as external symbols.
Writable block-scope `static` objects get local ELF object symbols and separate
storage per declaration. Code uses RIP-relative relocations to access `.bss`
without an initializer or `.data` with an explicit initializer. In the
[kernel entry](../../../kernel/src/main.c), `boot_info` occupies 7424 bytes
at offset 24 in the object's `.bss`. Freestanding static address initializers
can refer to visible static objects. Addresses of automatic objects are rejected.
Kernel linking uses no user runtime. A `_Bool` occupies one byte, stores 0 or 1 and
returns in AL. Nonnegative enums use unsigned four-byte storage.
The [HID keyboard decoder](../../../kernel/src/drivers/input/usb_hid.c) uses 101 four-byte
key codes and eight four-byte modifiers. These local tables use the read-only section
symbol at offsets 0 and 404. The [keymap](../../../common/text/keymap.c) uses local
object symbols for file-scope tables and section offset 3708 for keypad navigation.
The four read-only [VirGL](../../../kernel/src/drivers/virgl.c) shader strings start at
offsets 0, 59, 356 and 466. Each includes its terminator. Two zero bytes align the
six 32-bit triangle indices at 676. Block enumerators consume no stack slots.
The [FAT name decoder](../../../kernel/src/fs/fat_name.c) stores 210 folding
records of 16 bytes each. A NUL-terminated UTF-8 replacement character starts
at offset 3360 and the 13 long-name slot offsets start at 3364.
Members use natural alignment by default. A member `_Alignas` can raise the
record alignment to 16 bytes. Stack slots and `.bss` preserve this alignment.
A flexible array contributes padding for its starting offset but no elements.
Two-dimensional arrays store consecutive rows with the natural alignment of
their elements. Parameters retain the inner bound and pass a single row pointer.
Both `int32_t (*p)[2]` and the parameter `int32_t p[][2]` use an eight-byte stride.
The [mixer](../../../kernel/src/core/audio.c) passes two 32-bit accumulators per frame this way.
Direct calls, indirect calls and assignments check row types. One subscript selects
the row and the next selects the element.
Union members start at offset zero. The union size rounds up to the strictest
member alignment. An anonymous union in a structure exposes its member names
at one shared offset. A conditional expression selects the address of the live
record. Assignments, arguments and returns keep their normal copy semantics.
A `struct __attribute__((packed))` places fields at byte boundaries by default.
Nested ordinary structures retain their size and internal offsets. AMD64
integer accesses may be unaligned.

Function pointers occupy eight bytes. Indirect calls use the same System V
AMD64 argument registers and stack alignment as direct calls. Each of the 16
[IRQ registry](../../../kernel/src/core/irq.c) entries holds a callback and its
context, for 256 bytes in total. Record assignments copy the fixed-size object.
Direct and indirect calls take up to twelve explicit arguments. Integers and
pointers use RDI, RSI, RDX, RCX, R8 and R9 in order. Structures up to 16 bytes
with naturally aligned fields use one or two registers according to the bytes
occupied by members. If too few registers remain, the whole structure goes
on the stack and the next argument can still use any free register. Larger
structures and those with unaligned fields also pass by value on the stack.
Each stack argument rounds up to eight bytes and preserves 16-byte alignment
when required. RSP is 16-byte aligned before a call. At callee entry the first
stack argument is at `[RSP+8]`. Pass structures with flexible arrays by pointer.
Register returns use RAX and, for a second occupied eight-byte block, RDX.
For larger records or unaligned members the caller passes result storage
in RDI, shifting the explicit arguments. RAX returns the same address.
[Bidirectional tests](../../../user/compiler/tests/devices.c) cover key events,
two-register results, an unaligned record, a 24-byte result, mixed-width stack
arguments, separate copies of stack parameters and nested calls.

[Atomic operations](../../../user/compiler/expression.c) require naturally aligned
objects in ordinary RAM and constant memory orders. `__atomic_load_n`,
`__atomic_store_n` and `__atomic_exchange_n` accept byte-sized `_Bool` and 8/16/32/64-bit integers.
AMD64 matches the object width and uses `xchg` for exchanges and sequentially consistent stores.
Loads and stores also accept eight-byte function pointers. Stores require a callback with
the same signature or the literal `0`. Other atomic operations reject callbacks.
The following operations accept 8/16/32/64-bit integers only. `__atomic_fetch_add` and
`__atomic_fetch_sub` use `lock xadd`, negating the operand for subtraction.
`__atomic_fetch_or` merges completion bits in a `lock cmpxchg` loop. All three
return the original value. `__atomic_compare_exchange_n` uses a strong comparison
for both variants. Failure updates the expected operand with the observed value.
The failure order cannot exceed the success order or include release semantics.
`__atomic_thread_fence` accepts order constants 0 through 5. Relaxed emits no instruction.
Consume and acquire emit `lfence`, release emits `sfence`, and acquire-release and
sequential consistency emit `mfence`.
The freestanding `sfence` template requires a `"memory"` clobber. `__builtin_ctz`
and `__builtin_clz` scan nonzero 32-bit inputs or 64 bits with the `ll` suffix.
BSF and BSR need no runtime support.
The `cpuid` template preserves RBX and writes four 32-bit results. The timer
template executes `lfence` on either side of `rdtsc`.
The [APIC driver](../../../kernel/src/arch/x86_64/apic.c) uses `+a` to read and write EAX.
The compiler evaluates the lvalue address once and clears ECX before `cpuid`.
The other form takes explicit `a` and `c` inputs. With `rdmsr`, the `c` input selects
the register and `=a` and `=d` receive the low and high 32 bits. The `wrmsr`
inputs `c`, `a` and `d` supply the index and both halves in order. It requires a
`"memory"` clobber. Both MSR instructions require kernel privilege.
[ATA](../../../kernel/src/arch/x86_64/ata.c) transfers sectors through a 16-bit data port.
[PCI](../../../kernel/src/arch/x86_64/pci.c) saves and restores its selector with
32-bit access and writes 16-bit control fields. Input requires an `=a` lvalue,
output uses `a` and both take an `Nd` port. The `inw` and `outw` forms emit
`66 ed` and `66 ef`. The `inl` and `outl` forms emit `ed` and `ef`. Port
templates accept an optional `"memory"` clobber.
The [page table code](../../../kernel/src/arch/x86_64/paging.c) uses
`mov %%cr3, %0` with `=r` and a 64-bit integer lvalue. Both `mov %0, %%cr3`
and `invlpg (%0)` require a 64-bit `r` input and a `"memory"` clobber.
The compiler uses RAX for the operand. The ordinary page table object exports
neither the test allocation limit nor the shared branch check.
[Context initialization](../../../kernel/src/arch/x86_64/context.c) reads CR0 and CR4
with the same constraints as CR3. The combined template takes two 64-bit integers
and a byte pointer with `r` constraints and a `"memory"` clobber. It writes CR0 from RDX
and CR4 from RCX, runs `fninit`, then executes `fxrstor64` at the address in RAX.
The caller must supply a 16-byte-aligned 512-byte state image. The read-only
`initial_fx` image has x87 control word `0x037f` at offset zero, MXCSR `0x1f80`
at offset 24 and zeros elsewhere.

[Exception dispatch](../../../kernel/src/arch/x86_64/exceptions.c) reads CR2 with the same constraints as CR3.
[Interrupt control](../../../kernel/src/arch/x86_64/interrupts.c) accepts `cli`, `sti`,
`pushfq; popq %0` and `pushfq; popq %0; cli` with a `"memory"` clobber. The last
two use `=r` and a 64-bit integer lvalue. The save sequence reads RFLAGS into RAX
before clearing IF. Restore uses the saved IF bit to enable or disable interrupts.
The exception, IRQ and MSI entry tables use `R_X86_64_PC32` references to read-only
data defined in assembly.

With `-ffreestanding`, a writable file-scope `static` definition with an initializer may
specify `section` and optionally `used`. Supported names are `.data.*` with a nonempty suffix,
`.limine_requests_start`, `.limine_requests` and `.limine_requests_end`. Names contain only
ASCII letters, digits, underscores and dots. The limits are 63 bytes per name and 16 distinct
named sections. Objects in each section retain declaration order and alignment. Arrays of
at least 16 bytes get 16-byte alignment. Each object rounds up to eight bytes against the
128 KiB shared with ordinary initialized data. Address initializers requiring relocations
are rejected. These sections target kernel links. The first read-only segment contains the
three 16-byte aligned request sections in start, requests and end order.

The separate [static kernel linker](../../../user/compiler/kernel.c) accepts
up to 13 arguments after `cc -kernel OUTPUT`. Each is a file or an `@LIST`
expanded in place. The total limit is 128 objects including System V `ar` members.
Lists use one path per line with LF or CRLF, literal spaces and an optional final
newline. Paths may contain up to 1023 bytes. Empty lines, control bytes and
nested lists are rejected. The limit is 128 KiB per list and 256 KiB including
terminators across all lists. Objects and archives are limited to 2560 KiB each.
Input snapshots share mappings of up to 16 MiB under the process's 32 MiB
mapping budget. The linker includes every object in order, skipping archive
indexes and long-name tables. It resolves strong globals, locals and section
symbols with AMD64 static relocations `64`, `PC32`, `PLT32` and `32S`.
The base is `0xffffffff80000000` and the entry symbol is `kmain`. Four
4 KiB-aligned `PT_LOAD` segments hold read-only Limine requests, executable
read-only code, read-only constants and writable data. The last segment
includes page-aligned zero-fill. Limits are 1200 KiB on disk and 12 MiB for
BSS. The fixed layout has no general script interpreter, kernel TLS, weak
symbols or dynamic relocations.

For the guest application linker, RELA records must target code in increasing,
non-overlapping order. Named global
PC32 and function PLT32 references have addend -4. Local references may include
an in-section offset. Thread-local symbols use STT_TLS and
[R_X86_64_TPOFF32](https://www.cs.dartmouth.edu/sergey/cs258/ABI/x86-64-abi.pdf#page=72)
with zero addend. The main program's TLS block ends at the thread pointer in
`FS:0`. The linker subtracts its size rounded up to 8 bytes from each offset.
Static binaries allow 65536 bytes and PIEs allow 65528 to leave room for
the system library's `errno`. Initialized `.tdata` and shared library output
remain open. Each image allows 32768 fixups including jump stubs and 63
runtime imports. Weak symbols, archive search and cross-file C prototype checks
are outside this subset. Keep declarations consistent across files. Link objects
before running a program. The runtime loader consumes only the linked image.

See the ELF generic ABI for [sections](https://gabi.xinuos.com/elf/03-sheader.html),
[symbols](https://gabi.xinuos.com/elf/05-symtab.html) and [relocations](https://gabi.xinuos.com/elf/06-reloc.html)
and the [AMD64 relocation formulas](https://docs.oracle.com/cd/E19253-01/817-1984/chapter7-2/index.html).

## SCNPKG01 package format

The [user package manager](../development/packages.md) loads directly from
validated bytes. The private `lib/` and version store are logical namespaces
in the package. A manifest can pin an exact SONAME to one tier, excluding
arbitrary paths. The user tier resolves that identity's selected release.
The system tier uses the boot archive. Missing pins and mismatched images fail.

Use little-endian unsigned 32-bit integers and NUL-terminated zero-padded
ASCII fields. The package limit is 8 MiB.

| Location | Layout |
| --- | --- |
| 64-byte header | 8-byte magic SCNPKG01, 32-byte name, positive release, 1 to 32 entries, total bytes, CRC32, kind (app 0 or user runtime 1), reserved zero |
| Each 80-byte entry | 64-byte name, role, file offset, byte count, source |
| Payload | Contiguous images in entry order. Start with a PIE or runtime matching the package name. A user runtime has just one entry |
| 24-byte selection | 8-byte magic SCNSEL01, prior complete package record number, release, package CRC32, record CRC32 |

Application names start with a lowercase letter and continue with lowercase
letters, digits, hyphens or underscores. Package names fit in 31 bytes. User
runtime names are lowercase library identities. Roles 0 to 4 denote the main
program, private lib, private store, user runtime and binding. Names are
unique within a role. Bindings are empty and specify source 1 to 4 for
private lib, private store, user runtime or system. Other entries have source
zero. Compute CRC32 over the file with its own checksum field zeroed.
Package buffers and all images share the process mapping budget. After
releasing loading rights, `pkg run` calls the application in the same
process with its name followed by the remaining original arguments.

