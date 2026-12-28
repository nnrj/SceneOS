# Processes and system calls

## Kernel contract

`scene_process_spawn` in `scene/process.h` requires ordinary context and active PIT
preemption. A synchronous loader populates a fresh space and returns an executable
user entry. It must not retain references or attach workers. The kernel maps a
64 KiB writable NX stack with an unmapped guard on either side. Initial RSP is
`0x7ffffffff000`, RDI holds the PID and other GPRs start at zero. This version
supports integer code only, with no FP, SIMD or TLS context. Each process has
one user thread with a private kernel stack. Loader, permission, stack or worker
failure releases private mappings and leaves the output PID unchanged.

PIDs start at one and never repeat. Kernel threads share parent identity zero.
Exit status includes a signed 32-bit `code`. Normal exits have zero `fault`.
User faults record vector plus one, an error code and either the fault address
for page faults or the instruction address. Synchronous user exceptions end
the owning process. Kernel exceptions, NMI, double fault and machine check
retain fatal diagnostics.

The parent can poll with `scene_process_try_wait`. Workers can block with
`scene_process_wait`. Failure preserves output. Waiters recheck by PID and
only one consumes an exit. Interrupts stay masked from status publication
through the worker switch. Reaping releases the worker stack and space pin
before destroying the private root. Bootstrap reaps adopted orphans.

## User ABI

See `include/scene/abi.h` for shared numbers. On x86-64 use `int 0x81` with
the number in RAX and arguments in RDI, RSI, RDX, R10, R8 and R9. RAX returns
the result or a negative error. Unknown calls return -38. The kernel checks the
hardware entry frame, enables interrupts during the call and masks them for
return. The focused `int 0x80` gate is absent in ordinary and process builds.

| Number | Name | Behavior |
| --- | --- | --- |
| 1 | EXIT | Exit with the low 32 bits of argument one, never return |
| 2 | GETPID | Return the current PID |
| 3 | YIELD | Rotate voluntarily and return zero on resume |
| 4 | CLOCK_NS | Return monotonic nanoseconds |

## Validation

`--process` runs two private busy loops at identical addresses. Both must be
preempted without issuing calls before the kernel releases them separately.
Tests cover loader failure, invalid entry, guard collisions, waiting, duplicate
reaping, a code write, stack guard read, divide by zero, forbidden interrupt,
bad RSP and invalid opcode. A peer must survive and exit normally. Two rounds
check free pages, heap use and thread count. The focused payloads are built-in
bytes. Ordinary boot does not yet load external programs.
