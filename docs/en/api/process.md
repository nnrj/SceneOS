# Processes and system calls

## Kernel contract

`scene_process_spawn` in `scene/process.h` requires ordinary context and active timer
preemption. A synchronous loader populates a fresh space and returns an executable
user entry. It must not retain references or attach workers. The kernel maps a
64 KiB writable NX stack with an unmapped guard on either side. Stack top is
`0x7ffffffff000`. RDI holds the PID and other GPRs start at zero. ELF64 RSP
points to a 16-byte aligned argument block containing a 64-bit argc, the argv
pointers and a null pointer. Raw probes use the top directly. Each process has
one user thread with a private kernel stack. Threads start with an empty x87
stack, control word 0x037f, MXCSR 0x1f80 and zero data registers. The scheduler
preserves x87, MMX and SSE through SSE2. System calls take GPR arguments.
AVX and XGETBV remain unavailable. Loader, permission, stack or worker failure
releases private mappings and leaves the output PID unchanged.

The loader returns the entry and thread pointer in `struct scene_image_start`.
Images without TLS use zero. Nonzero pointers must be 16-byte aligned below
the stack reservation, refer to writable NX user memory and point to themselves.
The x86-64 entry loads the pointer in FS base and clears GS base. Reserve FS for
the runtime. See [static TLS](../development/user-programs.md).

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

The runtime's `scene_call` preserves negative returns and records the positive
error number for -1 through -4095 in thread-local `errno` from `<errno.h>`.
It starts at zero. Success leaves the previous value intact.

See `include/scene/abi.h` for shared numbers. On x86-64 use `int 0x81` with
the number in RAX and arguments in RDI, RSI, RDX, R10, R8 and R9. RAX returns
the result or a negative error. Unknown calls return -38. The kernel checks the
hardware entry frame. CPU and clock queries keep interrupts masked.
Other calls enable interrupts during execution and mask them again for return. The focused `int 0x80` gate is absent in ordinary and process builds.

| Number | Name | Behavior |
| --- | --- | --- |
| 1 | EXIT | Exit with the low 32 bits of argument one, never return |
| 2 | GETPID | Return the current PID |
| 3 | YIELD | Rotate voluntarily and return zero on resume |
| 4 | CLOCK_NS | Return monotonic nanoseconds |
| 5 | SEND | Target PID, source address, byte count and deadline |
| 6 | RECEIVE | Output `struct scene_message` address and deadline |
| 7 | ALLOW_SENDER | Sender PID and 1 to grant or 0 to revoke, return zero on success |
| 8 | SPAWN | argc and argv array address, return the child PID |
| 9 | WAIT | Child PID and optional status address, return the reaped PID |
| 10 | WRITE | Descriptor, buffer address and length, return the byte count |
| 11 | GETPPID | Return parent PID, zero for init and orphans |
| 12–22 | Files, pipes and redirection | See [descriptors and paths](storage.md) |
| 23–25 | DISPLAY, PRESENT, INPUT | See [desktop permissions and arguments](desktop.md) |
| 26 | TRY_WAIT | Nonblocking WAIT, returning 0 for a live child |
| 27 | WINDOW_PARENT | Query server PID from a direct desktop child |
| 28 | INPUT_RAW | Desktop-only [key positions and pointer events](desktop.md) |
| 29 | SLEEP_UNTIL | Absolute monotonic nanoseconds. Returns 0 for past or elapsed deadlines, -125 on cancellation, -22 for UINT64_MAX |
| 30–33 | MKDIR, UNLINK, RMDIR, STAT | See [directories and file metadata](storage.md) |
| 34–35 | RENAME, PUBLISH | See [moving and publishing files](storage.md) |
| 36 | LIST_EX | Directory, index, buffer and capacity. See [long names](storage.md) |
| 37 | MAP_ANON | Byte length in, page-aligned zeroed private writable non-executable region address out |
| 38 | UNMAP | Exact base of a live anonymous region, releases the entire region and returns zero |
| 39–41 | FS_REVISION, FS_GUARDED, DIR_INDEX | See [revision and conditional operations](storage.md) |
| 42 | PCI_INFO | [Read a 16-byte PCI boot record by index](pci.md) |
| 43 | CPU | Selector 0 returns the executing CPU index, 1 the available mask and 2 the caller's affinity |
| 44 | AFFINITY | Replace the caller's user execution mask with a nonempty subset of available CPUs, returning zero |
| 45 | AUDIO | [Open, write, set gain, drain and close the process PCM stream](audio.md) |
| 46 | REQUEST | Call a user service, receive a request, reply or check an active caller |
| 47 | SERVICE | Look up a service PID registered by the kernel |
| 48 | NIC | [Ethernet operations](network.md) for the authorized network service |
| 49 | RANDOM | Nonblocking virtio-rng read of 1 to 256 bytes, possibly short |
| 50 | LINK | [Page sealing and release by the archive interpreter or package manager](runtime-linking.md) |
| 51 | ABI | `scene_abi_query(info)` reports the native ABI and call bitmap |
| 52 | DIR_REVISION | [Direct child revision for a directory](storage.md) |
| 53 | PRESENT_SCALED | [Present a logical rectangle from the desktop](desktop.md) |
| 54 | COMPOSE | [Submit a bounded batch of desktop layers](desktop.md) |
| 55 | PROJECT | [Draw projected windows and a pointer overlay](desktop.md) |

Pass six zeros to ABI to query the size or a writable address, capacity of at least
32 and four zeros to read the record. Both return 32 on success. Spare space
is untouched. Invalid combinations return -22 and failed copies return -14.
`struct scene_abi_info` contains four 16-bit fields (major 1, minor 1, machine 62,
reserved 0), two 32-bit fields (size 32, page size 4096) and two unsigned 64-bit
words. Bit `n%64` of `calls[n/64]`, counting from the low bit, reports whether
call n is implemented. Currently 1–55 are set. Device presence, permissions and
service restrictions still apply. Older kernels may return -38 for unknown calls.
See the [compatibility policy](../project/compatibility-policy.md).

`scene_random(data, size)` takes an address, length and four zeros. It returns the
number of bytes written. Absent hardware returns -19, no completion -11, invalid
arguments -22, bad address -14 and device error -5. Callers handle short reads.
This interface depends on the random source provided by the VM.

Pass zero for unused arguments. Each process can hold up to 32 regions of
1 byte through 16 MiB each. Total rounded to 4096 bytes per region cannot
exceed 32 MiB. Each region has an unmapped page at either end. Existing image
mappings take precedence. Exceeding the budget or running out of frames
returns -12. Slot exhaustion returns -28. Invalid lengths, interior, freed
or non-anonymous bases return -22. The runtime's `scene_map` returns a null
pointer and sets errno on failure. `scene_unmap` retains negative errors.
Discard freed pointers as addresses can be reused. Children do not inherit
regions. Remaining pages are reclaimed with the private space at reap.

`SPAWN` takes 1 to 16 arguments of up to 1024 bytes each including the final
zero. The temporary copy lives on the kernel heap and is freed on success and failure. Argument zero is an absolute or relative executable path in the boot archive.
Pointers and strings are copied before spawning. A missing file returns -2,
oversized arguments -7 and loader failure -8. Non-child or duplicate waits
return -10. Invalid output returns -14 and preserves status for retry. FDs 1
and 2 initially connect to serial. See [user programs](../development/user-programs.md).

## Process affinity

`scene_cpu_index()` samples a logical index with zero for the BSP. A task with
multiple allowed CPUs can move immediately after the sample.
`scene_cpu_available()` and `scene_cpu_affinity()` return the schedulable and
allowed masks. On success `scene_set_affinity(mask)` takes effect before the
next user instruction. Kernel services may run on the BSP regardless of mask.
Kernel-launched programs start with all schedulable CPUs. Both `spawn` and
`spawn_io` copy the parent's current mask. A child can change its own mask
independently. Affinity offers no privilege separation. Calls 43 and 44 require
unused arguments to be zero. Invalid selectors, reserved arguments, empty masks
and unavailable bits return `-SCENE_EINVAL` and leave the mask unchanged.
Only bit zero is available on a single CPU or in PIC mode.

## Restricted responders

The resolved read-only archive image selects an immutable responder profile
for `/bin/intent`. It does not inherit the parent's descriptors or working
directory. Redirection is refused. Allowed calls cover exit, PID, parent PID,
CPU queries, monotonic time and request operations 1, 2 and 3. Other calls
return -13 including file and device access, service lookup, outgoing calls,
mailboxes and spawning. Native applications keep their usual permissions.
Arguments and model scores have no effect on this profile.

## Synchronous service requests

Requests use a separate queue with mailbox permissions and parent relationships.
A public service registered by the kernel also accepts requests from unrelated
processes. This does not grant mailbox access.
Call 46 takes operation, peer or token, user buffer, value and two zeros.
The 2080-byte `scene_request` contains three 64-bit fields token, sender and
deadline, a 32-bit size, a zero reserved word and 2048 payload bytes. The
kernel supplies identity, token and deadline and clears unused bytes. Each
single-threaded process has at most one outstanding call. Receive in publication
order. Deadlines are absolute monotonic nanoseconds, with `UINT64_MAX` for no limit.

| Operation | Runtime | Success |
| --- | --- | --- |
| 0 | `request_call(pid, &r, deadline)` | Send r.size bytes (1–2048), wait, replace the record and return reply length |
| 1 | `request_next(&r, deadline)` | Peer zero. Take the next request and return length. Bad copy-out permits retry. Deadline zero polls once |
| 2 | `request_reply(token, bytes, size)` | Only the receiver can reply, once. Return reply length (1–2048). Bad input address permits retry |
| 3 | `request_peer(token)` | Other arguments zero. Only the original receiver can query the active caller PID |
| 4 | `request_parent(token)` | Same as 3, returning the caller's current parent PID |
| 5 | `SCENE_REQUEST_ALIVE` | Registered aid only. Pass a nonzero PID. Return 1 for live, 0 otherwise, -13 for unauthorized |

Call 47, `service_pid(id)`, requires zero trailing arguments. Service 1 is
[networking](network.md) and 2 is [automation](ai-operation-protocol.md).
Both accept public requests. Service 3 identifies init without extra rights.
Service 4 identifies the display owner launched by init from the read-only archive.
It accepts synchronous requests from aid alone. Exit revokes registration.
Absent services return -19, invalid numbers -22.

Zero-deadline calls return -11 without publication. Errors include -110 timeout,
-35 call cycle, -22 invalid argument, -14 bad buffer, -13 denied or revoked,
and -3 service exit or a stale, duplicate or foreign reply. Expiry during receive
copy-out returns -125. Revocation and expiry invalidate tokens. External effects
can remain. Check the caller before side effects and reconcile uncertain outcomes
before retrying.

## Interprocess messages

Identity and parent queries, sleep, yield, mailbox operations and read-only
PCI queries can execute on the caller's CPU. Creation, exit and reaping stay
on the BSP. Registry publication, unlink, reparenting, permissions and queue
changes share the wait predicate lock. User copies run outside it. The sole
receiver owns the head until its copy succeeds. Other CPUs only append.
Waking senders recheck the peer's PID, liveness and permission.

Each process has an eight-entry FIFO mailbox. Messages carry 1 to 128 bytes.
The kernel records sender PID and length, zeroes unused payload bytes and
copies out the full 144-byte record. Send and receive return payload size.
Parents and children can send in both directions. The receiver can grant
up to eight additional senders. Self-send is invalid. Revocation leaves queued
messages intact. Blocked sends recheck permission. Exit clears grants for the
departing sender and wakes senders waiting for the departed receiver.
Receive waits for any source.

Deadlines use absolute monotonic nanoseconds. Zero polls once and
`UINT64_MAX` waits indefinitely. Send copies data before attempting enqueue.
Receive validates and writes the whole destination before consuming a message.
Sleeping senders retain no pointer to the destination mailbox. Errors include
-3 gone, -11 would block, -13 access denied, -14 bad address, -22 invalid
argument, -28 grant table full, -90 too large, -110 timeout and -125 cancelled.

## Validation

`--process` runs two private busy loops at identical addresses. Both must be
preempted without issuing calls before the kernel releases them separately.
Tests cover loader failure, invalid entry, guard collisions, waiting, duplicate
reaping, a code write, stack guard read, divide by zero, forbidden interrupt,
bad RSP and invalid opcode. A peer must survive and exit normally. Two rounds
check free pages, heap use and thread count. The focused payloads are built-in
bytes. Ordinary boot loads separate ELF64 files.

Both rounds check clean registers at entry, MMX across a yield, x87 and XMM0–15
after preemption, x87 divide by zero, misaligned FXSAVE and XGETBV traps.
See [build and run](../development/build-and-run.md) for hardware validation
of SSE divide by zero and invalid MXCSR.

With multiple CPUs, `--ipc` pins both endpoints and records successful
sends and receives on every CPU. After both endpoints are ready, mailbox
operations must not make extra trips to the BSP. Eight competing senders
then block together. Separate rounds verify per-sender order across 256
messages and delivery of `-SCENE_ESRCH` to every waiter on receiver exit.

`--ipc` uses two Ring 3 peers to check empty queues, timeout and denied sends.
It fills the queue and verifies the ninth send actually blocks before testing
FIFO wrap, revocation and receiver exit separately. A failed receive is retried
across a page boundary, checking identity, length, data and padding. Final
checks cover processes, workers, heap use and free pages.
