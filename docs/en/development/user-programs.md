# Boot filesystem and ELF64 programs

## Ordinary boot

```powershell
python tools/scenectl.py smoke --timeout 15
Get-Content build/dev/serial.log -Tail 10
```

The build produces separate `scene-kernel.elf`, `init.elf`, `sh.elf` and utility
files. While preparing media, `scenectl.py` sorts the programs by name and
writes an uncompressed [CPIO newc](https://docs.kernel.org/driver-api/early-userspace/buffer-format.html)
archive at `/boot/initramfs.cpio`. The [Limine configuration](https://github.com/Limine-Bootloader/Limine/blob/trunk/CONFIG.md)
loads it via `module_path`. The archive omits host timestamps. The kernel
borrows module bytes and indexes up to 64 regular files, rejecting truncation,
missing trailers, duplicates, dot components, links and out-of-range records.

Bootstrap enables two-tick PIT slices and loads `/bin/init` from the read-only
root. The runtime reads arguments on the private stack, calls C `main` and
passes its return code to `_Exit`. Init spawns and waits for `/bin/echo`.
Bootstrap reaps init. The serial log shows these lines in order.

```text
ELF64 entry: /bin/init
SceneOS user program launched by init
Init waited for /bin/echo
Init process reaped
```

The framebuffer still shows the static boot scene. User programs write serial
output via [system calls](../api/process.md). The runtime in `user/libc`
provides startup, string and memory operations, output, process and messaging
functions. It implements early SceneOS interfaces with limited POSIX coverage.

## Loader limits

The kernel validates [ELF program headers](https://gabi.xinuos.com/elf/07-pheader.html)
for little-endian static x86-64 ET_EXEC. Limits are 64 program headers and
4096 image pages. PT_LOAD segments use increasing virtual addresses and
disjoint pages. Read permission is required, W+X forbidden and file and
virtual page offsets must match. Entry must point into file-backed executable
bytes. Prefixes, tails and BSS start at zero. Interpreters, dynamic linking,
TLS, executable stacks, out-of-range data and stack collisions are rejected.
Spawn rolls back the unpublished address space after any loading failure.

## Validation

`python tools/scenectl.py smoke --programs --timeout 15` adds a separate
`/bin/lifecycle`. Two process trees check arguments, data, multi-page BSS,
parent-child messages, a wait retry after bad output, a read-only code fault
and orphan adoption. Kernel checks cover malformed archives, 17 ELF field
mutations, free pages and heap recovery. The normal boot chain still follows.

## User shell

`/bin/sh` accepts a command via `-c` or reads lines from standard input. It
supports single and double quotes, escaping, up to eight pipeline stages,
input on the first stage and truncating or appending output on the last.
Bare command names resolve in `/bin`. Builtins are `help`, `cd` and `exit`.
Programs include `echo`, `cat`, `ls`, `pwd`, `upper` and `wc`. Variable expansion,
globs, background commands and job control remain pending.

```sh
cd /data
echo "hello SceneOS" | upper > msg.txt
cat msg.txt
wc -c < msg.txt
ls /bin
```

`--shell` checks prompts in a multiline pipe session, failed-command cleanup,
reader exit, 8193 bytes over 4096-byte pipes, redirected contents and statuses.
