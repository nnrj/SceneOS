# Kernel thread interfaces

`scene/thread.h` provides pre-stable kernel-internal APIs for BSP and AP
threads sharing higher-half kernel mappings. Initialization, create, yield, wait, exit,
and reap require ordinary context with IF set. Invalid calls return false or
`SCENE_WAIT_INVALID`. Invalid exit calls panic. NMI/exception handlers must not
call these operations.

BSP initialization requires x87, MMX, FXSR, SSE and SSE2. Each thread owns its
floating-point state. Kernel C, IRQ handlers and synchronous AP jobs use only
GPRs so they preserve interrupted user state. Switches also preserve the FS
and GS selectors and bases. Kernel code must not depend on user TLS.

## Parallel kernel threads

- `scene_thread_parallel_cpus()` returns the schedulable AP mask indexed by
  [online CPU](cpu.md). Bit 0 is reserved. The mask is zero before setup,
  on one CPU and on the PIC path.
- The BSP may call `scene_thread_create_parallel(entry, context, priority, affinity, id)`
  after enabling preemption. Use a nonempty subset of the AP mask. Workers
  share the 32-slot limit and have guarded stacks and separate floating-point
  contexts. Publication follows the ID write. Execution may precede return.
  Entries use the kernel root. They can perform protected memory operations,
  read time and their own ID, nest preemption exclusion, yield, change their
  own affinity and exit. Synchronize all mutable shared data.
- `scene_thread_set_affinity(mask)` is for a schedulable AP worker. Excluding
  its current CPU switches to the dispatcher and resumes on an allowed CPU
  before returning. An invalid mask or preemption exclusion leaves it unchanged.
- The BSP reads `scene_thread_get_parallel_info(id, out)` for affinity, last CPU
  (initially zero), dispatches, migrations, timer and deferred switches and
  watchdog activity. Switch counts update on return to the dispatcher.
  Ordinary snapshots, priority updates and reaping remain available to the
  BSP. An ordinary BSP worker can join an AP worker.
- `scene_thread_parallel_for(work, context)` requires a schedulable BSP worker.
  It runs slice zero locally and pins each other slice to the corresponding AP.
  The caller covers any failed submissions. It returns the number of participating
  CPUs after completing every slice and reaping all workers. Invalid context or
  callback returns zero before starting. Slices must keep the supplied context live.

BSP and AP workers can share wait queues, sleep, wake peers and cancel waits.
Any worker CPU may issue [block requests and FAT32 file I/O](storage.md).
Process lifecycle, path management, device control and worker creation and
collection remain on the BSP. Synchronous AP jobs have no current thread and
`scene_thread_current()` returns zero there. AP threads must refresh CPU indices
after potential preemption.

[Process threads](process.md) can execute across CPUs.
`scene_thread_preemption_get_info` counts transfers to APs in `user_exports`
and back to the BSP in `user_returns`. Each return accumulates AP timer
preemptions in `user_ap_slices`, migrations between APs in `user_ap_migrations`
and the union of visited APs in `user_cpu_mask`. This mask excludes the BSP.

## BSP interfaces and common operations

| Interface | Contract |
| --- | --- |
| `scene_thread_init()` | Call once after owning page tables and enabling interrupts; bootstrap receives ID 1 with no worker stack allocation; repeat calls fail |
| `scene_thread_create(entry, context, id)` | Create a READY worker, growing on demand up to 32. Null entry/output, exhaustion or allocation failure return false without changing the output ID. Context may be null and remains caller-owned |
| `scene_thread_create_with_priority(entry, context, priority, id)` | Same contract as create. Set priority before publishing the ID. Invalid levels also fail without changing the output |
| `scene_thread_create_in_space(space, entry, context, priority, id)` | Run a kernel entry with the selected [address space](paging.md), pinned until reap. Zero selects the kernel root. Plain create APIs always select the kernel root |
| `scene_thread_set_priority(id, priority)` | Ordinary context with IF set. Accept READY, RUNNING or BLOCKED workers. Invalid targets or levels return false. No scheduling, notification or wait queue reordering |
| `scene_thread_yield()` | Select the next READY thread; resume at the original call when scheduled again; no other candidate still returns true; before init or with IF clear returns false |
| `scene_thread_idle_once()` | Initialized bootstrap only, IF set, no recursion. Returns `SCENE_IDLE_INVALID` for invalid context, `SCENE_IDLE_ACTIVE` when skipping the hardware wait or `SCENE_IDLE_WOKE` upon return from that wait |
| `scene_thread_exit()` | Never returns; workers only; returning from entry exits automatically; mark EXITED while retaining stack and slot |
| `scene_thread_reap(id)` | Nonblocking release of an exited kernel worker's pages and slot when no join owns it |
| `scene_thread_sleep_until(deadline_ns)` | Block until a finite monotonic deadline in nanoseconds. Past deadlines and ordinary expiry return SATISFIED |
| `scene_thread_join_until(id, deadline_ns)` | Wait for and reap another kernel worker. Allows infinite wait. An exited target can be collected with deadline zero |
| `scene_thread_join(id)` | Wait indefinitely and return true on collection |
| `scene_thread_get_info(id, info)` | Copy a snapshot; invalid ID, null output, or missing init fail without changing output; preserve caller IF |
| `scene_thread_current()` | Current thread ID, or 0 before initialization |
| `scene_thread_preempt_disable()` | Enter one level of scheduling exclusion. Fails at UINT32_MAX |
| `scene_thread_preempt_enable()` | Leave one level. Fails at depth 0 |
| `scene_thread_preempt_depth()` | Current nesting depth, 0 before initialization. Preserves IF |
| `scene_thread_use_local_timer(enable)` | Select a source from schedulable bootstrap outside idle, with no workers and preemption stopped. Enabling requires an idle calibrated device. Duplicate selection fails |
| `scene_thread_uses_local_timer()` | Whether the local timer drives scheduling. False after watchdog fallback |
| `scene_thread_preemption_start(quantum_ticks)` | Count periodic events from the selected source and reset counters. Reject zero, unconfigured PIT, repeated start or invalid context |
| `scene_thread_preemption_stop()` | Return to cooperative scheduling and keep counters. Reject inactive mode or invalid context |
| `scene_thread_preemption_get_info(info)` | Copy a snapshot preserving IF. Returns false without modifying output for null destination or missing init |
| `scene_thread_count()` | Allocated records, including bootstrap and unreaped exits; 0 before initialization |
| `scene_thread_worker_capacity()` | Provisioned worker slots including unused slots, excluding bootstrap. Zero before init, then 8, 16, 24 or 32 |
| `scene_thread_wait(queue, condition, context)` | Workers only; check/enqueue atomically with IF clear and return true only when the condition succeeds; recheck after waking and block again if false |
| `scene_thread_wait_until(queue, condition, context, deadline_ns)` | Worker wait with an absolute monotonic nanosecond deadline. Returns `enum scene_wait_result` |
| `scene_thread_cancel_wait(id)` | Cancel only the currently linked wait for that ID. Returns false for stale IDs, expired or non-blocked waits and repeated cancellation. Preserves IF and permits maskable IRQ calls |
| `scene_wait_queue_wake_one(queue)` | Notify the scheduler for the FIFO head; return true on success, false for empty/invalid queues or missing init; maskable IRQ calls are allowed and never switch inline |
| `scene_wait_queue_wake_all(queue)` | Unblock all current waiters and return the count, or 0 for invalid/empty queues; same context rules as wake-one |
| `scene_wait_queue_pending(queue)` | Count linked waiters, or 0 before init/for invalid queues; already READY waiters are excluded |

Capacity starts at `SCENE_THREAD_INITIAL_CAPACITY` and cannot exceed
`SCENE_THREAD_CAPACITY`. Creation reuses holes before requesting another
heap group. Reaping releases consecutive empty trailing extensions. Capacity
does not guarantee successful stack or record allocation.

`scene_thread_id` is a monotonically increasing 64-bit ID; 0 is invalid. Slot
reuse never reuses an old ID; exhaustion rejects further creation.
`scene_thread_info` contains `id`, READY/RUNNING/BLOCKED/EXITED `state`, `priority`, `stack_bottom`,
and exclusive `stack_top`. Worker stacks are 32 KiB with unmapped guards on
both sides. On x86-64 the current worker's `stack_top` also supplies TSS RSP0.
Both bounds are 0 for bootstrap, whose execution and entry stacks are managed externally.
A snapshot does not extend lifetime. Callers must not use its addresses to
modify another thread's stack or treat it as a stable user-space ABI.

`scene_thread_priority` accepts `SCENE_THREAD_PRIORITY_LOW`, `SCENE_THREAD_PRIORITY_NORMAL`
and `SCENE_THREAD_PRIORITY_HIGH`. Plain create defaults to NORMAL. Bootstrap
reports NORMAL and runs separately from weighted rotation. Changes apply at
the next selection and leave the current slice intact. Continuously runnable
workers on one CPU get dispatch opportunities in a 1:2:4 ratio. Migrating workers
follow each CPU’s independent rotation. CPU time also depends on
yields, blocking and the length of non-preemptible regions.

Preemption defaults off. Start and stop require bootstrap outside idle with all
workers reaped, IF set and depth zero. `scene_preemption_info` holds
`quantum_ticks` (0 if off), `timer_switches` at IRQ return and
`deferred_switches` at outermost leave. Bootstrap must still drive idle or
yield. Each dispatch gives the selected worker a fresh time slice.

Region entry and leave require initialized thread context with IF set. Failure returns
false with depth unchanged. Nonzero depth rejects yield, idle and all waits
before testing conditions or consuming input. Exiting or returning from entry
with unmatched levels panics. IRQs still run and other waiters can be notified
or cancelled. IRQ-shared data still requires interrupt exclusion. If the slice
expired inside a region, the outermost enable switches once before returning.

Queries, wake and cancellation never schedule, may run with IF clear, and preserve
IF. Other mutations require IF set. Initialize `scene_wait_queue` with `{0}`;
never modify its private fields or copy/reset a live queue. Keep the queue,
condition function, and context valid until every wait call returns, even when
pending reaches 0. Conditions run with interrupts disabled, must not block or
enable interrupts, and may atomically acquire a resource on true. Update state
before waking; IRQ-shared conditions need the same interrupt exclusion.
Bootstrap cannot block on a queue. It must drive idle or yield so READY workers
can run. Idle requires a functioning periodic interrupt source. Each pass runs
up to 32 due callbacks and yields. An interrupt may wake an idle CPU without work.

`scene/wait.h` defines results with the `SCENE_WAIT_` prefix. `SATISFIED` means
the condition succeeded. Other results are `TIMED_OUT`, `CANCELLED`, and
`INVALID` (including finite waits without a clock). The initial condition
check comes first, so deadline 0 tries once. `SCENE_WAIT_FOREVER` reserves
`UINT64_MAX`. The original wait uses that value and returns true only for
`SATISFIED`. Wake counts exclude already expired nodes. Earlier notifications
get one recheck, then retain the original deadline on failure. Timeout and
cancellation skip rechecks, with no effect on future waits. Scheduling and
valid wake/cancel operations process expiry. PIT also checks deadlines while
any AP has a finite wait. Pending counts are snapshots.
Actual return time depends on scheduling latency.

Publish shared condition updates with atomics or explicit synchronization before
notifying peers. Predicates run under the wait lock. They can notify other
queues, but must avoid allocation, sleeping and locks that a notifier may hold.
A notification or cancellation can arrive after linking and before the switch.
The snapshot may still say RUNNING until the dispatcher consumes the wake.
Use successful join or reap to establish completion before releasing context.

Entry code and context must remain valid until the worker finishes. Preemptible
workers must protect shared mutable state. Individual [memory operations](../development/early-exceptions-and-memory.md)
provide internal exclusion. Multi-step operations and object lifetimes still
require caller coordination. Yield provides no SMP memory
barrier.

Sleep and wait require a schedulable worker with IF set. Only BSP workers call join. Join holds exclusive
collection rights. Invalid IDs, bootstrap, self, process threads, already claimed
targets and join cycles return INVALID. Timeout or cancellation releases the
claim immediately. The target may already have been reaped by another worker
by the time the call returns. Only the process layer collects process threads.
See [implementation and validation](../development/kernel-threads.md).
