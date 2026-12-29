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
entry and TLS. The first stage uses PIEs in `/bin` and system runtimes in `/share`
from the immutable archive. Other tiers follow with package installation.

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
  pages become read-only. Only the kernel-selected interpreter has call 50,
  permanently dropping it before executing any application code.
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

