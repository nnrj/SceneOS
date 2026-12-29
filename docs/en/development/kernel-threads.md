# Kernel threads and SMP scheduling

The first M3 stage provides cooperative BSP threads. The boot context becomes
a permanent thread alongside eight initial worker slots. All share higher-half
kernel mappings. Initial switches occur on yield, blocking waits or exit.
Normal boot enables preemption before creating the first user process.
PIT is the default.

## Parallel dispatch and migration

After [CPU discovery](../api/cpu.md) and [clock alignment](interrupts-and-time.md),
each AP measures its local timer over 15 ms of monotonic time to derive a
periodic reload near 100 Hz. APs without calibration can still run synchronous
jobs. The shared AP ready set accepts parallel kernel workers and migrating
processes. Ordinary kernel threads stay on the BSP. See the
[API restrictions](../api/kernel-threads.md).

The BSP publishes the slot after mapping its stack and setting its ID and
priority. Each AP pulls eligible threads from the shared set with an independent
cursor and four passes admitting LOW, HIGH, NORMAL and HIGH respectively.
The dispatch ticket lock protects selection, state and statistics. Release
it before allocation, switching, callbacks or IPIs. IF-clear contenders poll
TLB shootdowns. Disable preemption before indexing per-CPU memory lock depth.

Vector 48 charges a slice after local EOI. Idle APs stop periodic counting.
Each BSP PIT tick checks running APs. After 40 ms without progress, vector 50
asks the AP to check again, charge a tick and rearm the timer. The same vector
wakes dispatchers for synchronous jobs. The outermost preemption leave handles
deferred switches. Save registers, floating-point and segment state and return to
the dispatcher stack before republishing READY or setting a completion bit.
The BSP consumes completion bits on work IPIs or explicit checks, then notifies
joiners. Migration and reclamation require an inactive stack.

### User migration

A timer interrupt from user mode can expire a BSP quantum and move an
eligible process to the AP ready set. An AP-only mask also forces a handoff
before the first user instruction and on return from BSP services. The BSP
resumes its bootstrap stack and kernel root before publishing the suspended
context. An AP loads the private root and privilege stack top, then resumes
the original stack. Subsequent quanta can move between eligible APs. Each
process still owns a single thread whose pin holds the root until reaping.
Unmapping waits for every online CPU to acknowledge invalidation.

CPU and monotonic clock queries return directly. Identity, yield, sleep, mailbox,
pipe I/O, archive reads, FAT32 file I/O, seeks and read-only PCI calls may run locally
with interrupts enabled. Other calls and synchronous
user faults preserve the entire frame. The faulting CPU reads CR2 first for
page faults. The AP leaves the private root and stack before sending a
completion bit and IPI. The BSP sets the thread READY and resumes service,
including blocking or exiting. Process cleanup, path operations and controller commands
remain serialized on the BSP.

`python tools/scenectl.py smoke --process --cpus 4` runs twice. Both private
busy loops must migrate under preemption. Fault cases run on APs and check
fault addresses and peer survival. The test binds to every available CPU,
checking the actual CPU, clock, TLS, segment and floating-point state across
yields and identity queries. Reaping checks AP timer slices, CPU coverage,
balanced handoffs, free pages and heap usage. Single-CPU and PIC runs require
zero AP transfers.

### Kernel concurrency regression

`python tools/scenectl.py smoke --smp --cpus 8` runs two workers on one AP to
test busy-loop preemption, nested deferral and synchronous job insertion. It
then stops an AP timer and requires recovery. Twelve independent workers with
unrestricted AP affinity must run on every AP collectively. First dispatch is
reported separately. Each then moves to every AP. Checks include GPRs, XMM,
stack top, heap data, timeout, join and reclamation. Slice tests cover full
capacity, one slot left and ample room. `--desktop --cpus 4` requires successful
worker joins during actual desktop interaction.

## Shared resource audit

| Object | Concurrency boundary |
| --- | --- |
| IRQ registry and routing | Mask interrupts across attach, route, rollback, dispatch and detach. Free context after detach |
| Input | Mask interrupts across primary and subscriber updates, event IDs and wakeups. Desktop routes by focus |
| Software timers | Mask heap operations and restore IF before callbacks. Failed cancellation cannot establish callback completion |
| Memory and paging | Exclude preemption per operation and pin worker roots through reap. Callers own multi-step references |
| Processes and IPC | BSP creates and reaps. The wait lock protects registration, unlink, parent identity and mailboxes. Retain peer IDs over waits |
| Pipes and archive | Reserve ranges or offsets under the wait lock. Unlock before copying, notify after commit or rollback |
| FAT32 and block I/O | The wait lock protects FIFO volume handoff and controller queues. Keep ownership through commit and retain stacks and buffers through device completion |
| Display and input | Exclude scheduling across desktop publication and grant. A sole desktop worker owns the pending event and framebuffer writes |
| Serial | Exclude scheduling per kernel record or user write. Fatal diagnostics can interrupt ordinary output |
| Boot resources | Complete clock calibration, device initialization and read-only indexing before publishing user programs |

`--thread-preempt` spins a worker owning IRQ15. A competing worker needs a PIT
switch to run. It checks duplicate registration and wrong-context detach before
simulating one registered dispatch. The owner verifies callback count, detach
and IF restoration. Separate QEMU input injection checks real IRQ delivery.

## Scheduling and context

`core/thread.c` manages READY, RUNNING, BLOCKED, and EXITED states. Each pass
visits eligible READY workers in increasing slot order and returns to bootstrap.
Yield succeeds immediately if none is available.
Scheduling mutations and stack switches run with local interrupts disabled.
A resumed yield restores its saved IF; a new thread restores the IF captured
at creation before calling its entry. Create, yield, exit, and reap require
ordinary thread context with IF set, rejecting scheduling in maskable IRQs or
interrupt-disabled critical sections. This is not an SMP lock; NMI/exception
handlers must not call these operations.

The continuation interface in `scene/arch.h` forms the architecture boundary.
Core code does not interpret its storage. The x86-64 implementation lives in
`arch/x86_64/context.c/.asm`. A switch at a C call boundary saves RSP, RBX, RBP,
R12–R15, and the return address on the stack; the compiler handles caller-saved
registers normally. RET enters the new C trampoline with `RSP + 8` aligned to
16 bytes, following the
[x86-64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI/-/blob/master/x86-64-ABI/low-level-sys-info.tex).
The scheduler selects the incoming address space before swapping stacks.
CR3 changes only across different roots.
At startup check CPUID, set CR0.MP/NE and CR4.OSFXSR/OSXMMEXCPT, clear EM,
TS, OSXSAVE and FSGSBASE, then verify by reading back. Each continuation owns
a 16-byte aligned 512-byte image. With interrupts off the switch uses FXSAVE64,
FNINIT to clear stale x87 state, and FXRSTOR64 to load the next image.
New threads start from explicitly zeroed data registers even in reused slots.
See the [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html) for instruction semantics.
Kernel C disables x87, MMX and SSE. User C enables SSE2 and disables AVX.
Kernel code uses neither FS nor GS. The switch saves both selectors and hidden
bases. Restore selectors first and then the base MSRs so a selector load cannot
erase the thread pointer. User FSGSBASE stays disabled. See
[FS and GS](https://docs.kernel.org/arch/x86/x86_64/fsgs.html). `--process` checks different FS bases and GS
selectors after voluntary yield and timer preemption.

The x86-64 continuation keeps a separate privilege-entry stack top. With IF
clear, the switch writes this top to TSS RSP0 before assembly saves and restores
the live RSP. A worker uses the exclusive upper bound of its own stack. A zero
top selects the original 32 KiB bootstrap entry stack. Bootstrap execution
continues on the boot environment's stack. IST assignments remain unchanged.
An exiting worker switches away from its entry stack before reaping is possible.

## Worker priorities

Yield, wait, exit and PIT slice expiry use the same four-pass cycle. Passes
admit all workers, high only, normal and high, then high only. Each slot can
run once per pass. Continuously READY workers at fixed low, normal and high
levels get 1, 2 and 4 turns per cycle respectively. All-normal workers keep
their previous rotation order. Bootstrap can dispatch bounded timer batches
after every pass. Empty passes are skipped so even a lone low-priority worker
runs immediately. Idle probes consume no turn. Reaping the last worker resets
the cycle.

Priority changes affect later selections and leave slots and FIFO notification
order intact. Progress requires continuing yields or completed slices. A
non-yielding cooperative worker, long exclusion region or blocking callback
can still delay other workers. There is no real-time bound or priority inheritance.

## Non-preemptible regions

Each worker and bootstrap have their own 32-bit nesting depth. Pair
`scene_thread_preempt_disable()` and `scene_thread_preempt_enable()` in
ordinary context. Only updates briefly mask interrupts. Nonzero depth rejects
ordinary scheduling entries that could switch stacks. IRQ-shared data and SMP
still need separate protection. Keep regions short and balance all levels
before returning from a worker.

## Optional timer preemption

With all worker slots empty, bootstrap can set a nonzero slice measured in
delivered periodic events from the selected 100 Hz timer. Dispatch reloads the slice. Bootstrap
does not count down and still drives idle or yield. Device IRQs mark workers
ready. [Local scheduling](interrupts-and-time.md) charges slices on vector 48.

After the timer handler and EOI, the architecture calls the scheduler hook
on Ring 0 and Ring 3 returns with saved IF set. Interrupts remain masked and
assembly has saved the GPRs. An expired slice uses the existing continuation
switch. The interrupted worker keeps its IRQ frame on its own guarded stack.
When selected again it returns through the same call chain, restores GPRs and
executes `iretq`. No timer callback or wait predicate runs inside the IRQ.
In a non-preemptible region the remaining ticks saturate at zero. The outermost
leave coalesces the deferred ticks into one rotation.

Preemptible code must protect shared mutable objects. Local interrupt exclusion
covers scheduler mutations and software timer heap operations. Individual
[memory operations](early-exceptions-and-memory.md) exclude BSP preemption.
Workers coordinate multi-step transactions and object lifetimes. Preemption
uses two-tick slices on ordinary boot.

## Stacks and lifetime

The first eight records are static. Workers reuse holes first, then grow in
heap groups of eight. A cap of 32 bounds scans with interrupts disabled.
Only creation and explicit reaping change capacity. Reaping releases consecutive
empty trailing groups without moving live records, wait links or stacks.
Unreaped exits keep their slots. The heap reuses holes and releases whole
free tail pages above its four-page floor.

The stack region is `[0xffffc10000000000, 0xffffc10000140000)`. Each slot reserves
40 KiB: an unmapped guard page on each side of a 32 KiB kernel stack, backed by
fresh zeroed, writable, NX pages. This range is exclusive by convention until
the VM layer implements reservations; other modules must not map it. The
bootstrap thread keeps its existing stack and owns none of these pages.

Creation rechecks both guards, maps the stack, prepares the initial continuation,
then allocates a group if needed. Only success publishes the ID and capacity.
Failure unmaps and frees this attempt's completed stack
pages and preserves the output ID. IDs start at 1 and increase monotonically;
0 is invalid. Exhaustion rejects creation rather than recycling old IDs.
Slots can be reused without letting stale IDs refer to new threads.

Returning from the entry is equivalent to explicit exit. Exit marks the thread
EXITED and switches to another READY thread; it cannot free the stack it is
using. Another thread must reap it to unmap/free stack pages and release the
slot. Unreaped exits still consume capacity. The caller owns the context
argument and must retain it until the entry finishes. Bootstrap cannot exit
or be reaped, so a runnable return context always exists.

Removing the final stack mapping also releases empty dynamic intermediate
tables. Kernel workers require explicit collection. The process layer owns
process workers exclusively.
Input routing remains on the BSP. The heap uses the cross-CPU memory lock.

## Sleep and join

Worker sleep, join and condition waits share blocking, deadline and cancellation
paths. Sleep succeeds at its monotonic deadline. PIT or the optional local timer
wakes the CPU. Dispatch may run later. System call 29 uses the same path.

With interrupts masked, join rules out cycles, claims the target and waits
on its queue. Exit notifies and switches stacks before restoring interrupts.
Notification retains the claim until collection. Timeout and cancellation
release it during unlink. The resumed waiter then avoids touching the target.
Process ownership is recorded at creation for parent wait or orphan cleanup.

`smoke --thread-wait` checks no early wake, cancelled sleep, collection races,
deadline zero, three-worker cycles, target reuse before a cancelled joiner
resumes, tail group release and process ownership. Heap and physical page
counts must recover before real IRQ checks.

## Wait queues and input wakeup

Zero-initialize `scene_wait_queue` and retain it and the condition context until
all waiters finish. Never copy or reset a live queue. Workers call
`scene_thread_wait(queue, condition, context)`. The condition runs with IF clear
and must be brief, nonblocking, and must not enable interrupts. Checking it and
linking the waiter share one interrupt-disabled interval, preventing an IRQ
from being lost between those operations. An already satisfied condition
returns immediately; otherwise the thread becomes BLOCKED and switches out.

`wake_one` unblocks the FIFO head; `wake_all` unblocks all current waiters. Both
may run in ordinary or maskable IRQ context, preserve IF, and mark READY without
switching stacks in the handler. Execution still follows scheduler slot order;
batch wakeup does not promise execution order. A resumed waiter rechecks its
condition and rejoins the tail if false. Notification does not imply resource
availability. Update the condition before waking; state also modified by IRQs
needs the same interrupt exclusion. Use atomics for cross-CPU condition
updates. NMIs are outside the contract.

BSP and AP workers use a wait ticket lock across checks, insertion and removal.
Nested notification on one CPU reuses its ticket, allowing IPC enqueue to wake
a receiver. A fixed index exposes only linked records to peers, keeping dynamic
groups private to the BSP. Acquire the wait lock before the dispatch lock, poll
TLB requests while contending, and release both before switching.

When a wake races AP switch-out, record it and republish READY only after
leaving the old stack. In the other direction, pending bits and vector 50 let
the BSP manage its own ready states and join claims. Keep interrupts masked
between reading the CPU index and its TSS RSP0. PIT checks finite AP waits
and the BSP includes them when calculating its idle deadline. Input queues,
process lifecycle and device control still belong to the BSP. Process queries
and IPC run across CPUs. Never allocate, copy user data or do I/O under
the condition lock. Enqueue can notify with the same ticket. Reaping unlinks
under the lock and releases pages and process storage after unlocking.

`smoke --smp` exercises a mixed FIFO, batch notification, remote cancellation,
original deadlines after spurious wakes and PIT wakeup. Focused builds pause
real waiters just after linking, deliver a notification before either side
switches stacks and also cancel an AP at this point. Ordinary builds omit the hook.

Bootstrap cannot block on a queue. It drives idle and remains runnable even
when all workers wait. On ordinary boot the desktop reads via INPUT_RAW.
`scene_input_wait(event)` checks the primary queue with IF clear, immediately
consuming queued data or waiting for a successful IRQ1/IRQ12 enqueue.
[Independent subscriptions](input-and-ps2.md) have separate wait queues.
Close wakes all remaining readers. Consumers translate text outside IRQs.

## Deadlines and cancellation

`scene_thread_wait_until` and `scene_input_wait_until` share absolute monotonic
nanosecond deadlines. An initial check may acquire a resource immediately.
Ordinary notifications retry under the original deadline. Timed-out or cancelled
waiters skip that check on resumption, leaving late input queued. ID-based
cancellation affects only the currently linked call. Callers must coordinate
successive waits by the same worker.

Before choosing the next thread, notifying a nonempty queue, or cancelling
a blocked wait, the scheduler scans up to 32 provisioned worker slots with IF clear.
It samples time once if any wait is finite and unlinks all expired nodes
before notification or cancellation. Embedded bidirectional links allow one
transition to READY per node. No software timer slots or IRQ-side condition
calls are needed. Queries leave expiry alone. Actual return requires scheduling.

## Bootstrap and idle

After boot, bootstrap loops over `scene_thread_idle_once()` without allocating
a worker. With IF clear it checks wait deadlines, READY workers and the software
timer heap root. Work skips the hardware wait. Otherwise the architecture layer
uses adjacent `sti` and `hlt`, returning with IF set. The
[Intel STI reference](https://intel.github.io/SDM/instruction/STI.html) describes
the interrupt shadow when entering with IF clear. This closes the check-to-sleep
gap for maskable interrupts. The guarantee excludes NMIs. Exceptions and panic
still halt permanently.

Each pass runs up to 32 due callbacks in normal context then yields once,
rechecking wait deadlines. A quiet system relies on PIT, device IRQs or
the local timer's earliest deadline. Dispatch can lag by more than
one tick. After returning from a hardware wait with PIT progress, bootstrap
prints `BSP idle interrupt wakeup: verified` once. Interactive serial mode
omits this message to preserve the prompt. The [desktop](../api/desktop.md)
handles graphical interaction.

## Validation

```powershell
python tools/scenectl.py smoke --threads --timeout 15
python tools/scenectl.py smoke --threads --pic --timeout 15
python tools/scenectl.py smoke --threads --tsc-clock --timeout 15
python tools/scenectl.py smoke --preset release --threads --timeout 15
python tools/scenectl.py smoke --thread-guard --timeout 15
python tools/scenectl.py smoke --preset release --thread-guard --timeout 15
python tools/scenectl.py smoke --thread-wait --timeout 15
python tools/scenectl.py smoke --thread-wait --pic --timeout 15
python tools/scenectl.py smoke --preset release --thread-wait --timeout 15
python tools/scenectl.py smoke --preset release --thread-wait --pic --tsc-clock --timeout 15
python tools/scenectl.py smoke --thread-idle --timeout 15
python tools/scenectl.py smoke --preset release --thread-idle --pic --tsc-clock --timeout 15
python tools/scenectl.py smoke --thread-preempt --timeout 15
python tools/scenectl.py smoke --preset release --thread-preempt --pic --tsc-clock --timeout 15
```

The thread test fills 32 slots from eight in each of three rounds. It checks circular order,
distinct register/stack canaries, ABI alignment, PIT progress during execution,
rejection with IF clear, exhausted capacity, explicit/automatic exit, unreaped
slots, stale IDs, and zeroing on reuse. Occupying the fourth stack page forces
creation to roll back the first three mappings. At worker nine, both guard
conflicts, a partial stack mapping and an exhausted heap with growth blocked
check ID, capacity, heap usage and free page counts after failure. After reap,
capacity must return to eight and every data page must be unmapped. All three
rounds check table, free and committed heap page counts against the original
baseline. The assembly test lives in the architecture directory and is linked
only for focused builds.

All three rounds check TSS RSP0 on worker entry and yield resumption, and
the bootstrap value on return and after reaping. Wait and preemption cases
also check the selected stack after blocking and PIT interrupt returns.

`--thread-guard` writes the lower guard from a real worker, requiring vector 14,
CR2 `0xffffc10000000000`, and a supervisor write to a non-present page. This case
has no `Bootstrap complete` marker and does not validate every stack-overflow
or double-fault path. Normal smoke rejects unexpected exceptions. All
focused modes are mutually exclusive and disabled in ordinary builds.

`--thread-wait` checks FIFO order, spurious wake rechecks, an already satisfied
condition, wake-all, IF preservation, invalid queues, and bootstrap rejection.
Seventeen waiters span three groups. Middle and tail cancellation, shrinkage,
regrowth, rejection of stale IDs and invalid links precede FIFO notification.
It covers zero deadlines, simultaneous expiry, skipping expired heads,
deadlines across spurious wakes, head/middle/tail cancellation, expiry racing
cancellation, stale IDs, and late input after cancellation.
A real input worker then consumes one buffered synthetic event. Bootstrap
emits each Monitor injection marker only after observing the worker BLOCKED.
Five hardware groups cover key press/release, motion, scrolling, and buttons,
for seven ordered events including the buffered one, with no loss. Bootstrap
uses idle between injections. Only input IRQs notify that consumer.

`--thread-idle` checks rejection of worker callers, IF clear and recursive
idle, ready-worker and due-timer fast paths, PIT progress, timeout, callback
wake and the per-pass limit on immediate rearming. It checks [software timer](interrupts-and-time.md)
ordering, growth, cancellation and reclamation with two preemptible workers.
Every ordinary non-fault
smoke run also requires the idle wakeup marker.

`--threads` tests two levels on bootstrap and the first worker of each round,
extra leave and IF-clear rejection, scheduling and wait rejection, condition
side effects, and PIT progress inside a region. Eight passes before and after
priority changes check each level's dispatch count and bootstrap timers. Other
cases cover changes while blocked, low-only readiness and invalid operations.
`--thread-wait` verifies FIFO notification across priority levels.

`--thread-preempt` runs two non-yielding assembly loops waiting for each other
for 12 rounds with two PIT ticks per slice. It checks GPRs, stack, a carry flag
probe, thread identity and switch counts. Two busy high/low workers in a heap group check
preemptions per pass over eight passes. Further checks cover nested deferral
over several ticks, timeout and software timers with a CPU-bound peer, and PS/2
press/release. Injection starts only after the receiver blocks and its busy
peer has been preempted. Stop/restart checks counter reset and runs a two-worker
memory test with a one-tick slice before restoring cooperative mode. Guard,
exception and page-fault tests remain separate.

The [Ring 3 test](ring3.md) reuses worker stacks for hardware privilege returns.
[Private address spaces](early-exceptions-and-memory.md) have a separate test.
See also [user processes and system calls](../api/process.md).
