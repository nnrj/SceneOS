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

## Language and linkage limits

- One translation unit with `int main(void)` or `int main(int argc, char **argv)`.
  Named function declarations and definitions, recursion, up to six integer
  or pointer parameters, block scope, zero-initialized globals, fixed-size
  one-dimensional arrays and local scalar initializers are available.
- Types include signed `char`, `int`, `long`, `void` and pointers. Use `size_t`
  for nonnegative lengths with the same arithmetic rules as `long`. Expressions
  include decimal and hex numbers, character and string literals, casts,
  `sizeof(type)`, indexing, address and indirection, integer operations,
  comparisons, short-circuit logic and assignment. Control flow includes
  `if/else`, `while`, `for`, `break`, `continue` and `return`.
- [Built-ins](../../../user/compiler/amd64.c) bind by name and arity to the
  system `scene-c@1`, including `puts`, `read`, `write_all`, `open`, `close`,
  `strlen`, `memcpy` and `scene_call`. Follow the actual [runtime declarations](../../../user/include/scene.h).
  Type checking is partial. The user stack is 64 KiB. Runtime recursion,
  pointers and array bounds are unchecked.
- Parsing depth is limited to 56, function frames to 32 KiB, global storage
  to 12 MiB and machine code to 1 MiB. Full preprocessing, structures, floating
  point, separate linking and an assembler remain open. Rebuilding the kernel
  or boot media independently is further work.

## Bootstrap acceptance

Host Clang builds the seed from [cc.c](../../../user/programs/cc.c). The boot
archive concatenates the same compiler fragments in include order into
`/share/cc.c`. The guest emits AMD64 instructions, PC-relative references,
[ELF64 PIEs and packages](../api/runtime-linking.md) directly. This requires
neither a compiler service nor writable executable mappings. The
[package manager](packages.md) starts installed programs.

`python tools/scenectl.py smoke --toolchain --virtio-disk --timeout 120` compares
two compiler generations and two sieve builds byte for byte on an isolated
test volume. It checks installation, arguments, exit status, recursion, pipes,
new guest source, diagnostics and publication conflicts. The host reads the
journal, directory tree and both FATs, repacks generated ELF files, compares
every output and installed copy and prints SHA-256 hashes. Ordinary `--console`
also builds, installs and pipes output without a test-specific init.
