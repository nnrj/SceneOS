# Processors and parallel jobs

Header `<scene/cpu.h>`. The bootstrap processor (BSP) runs the scheduler,
user processes and device interrupts. Application processors (APs) can run
bounded synchronous kernel jobs. Migration, load balancing and hotplug
remain future work.

- The BSP calls `scene_cpu_init(info)` once with interrupts enabled after
  thread, clock and paging setup. APs have separate execution stacks, GDTs,
  TSSs, exception stacks and local APICs. They share the kernel CR3 and IDT.
  Failure returns `false` and must stop boot to prevent use of a partial set.
- `scene_cpu_count()` returns the number online, from 1 through 8.
  `scene_cpu_current()` returns a dense index with zero for the BSP.
  The hardware APIC ID is separate.
- `scene_cpu_identity(index, &apic_id, &acpi_uid)` returns the hardware ID and
  firmware UID of an online xAPIC processor. Offline and invalid indices,
  PIC mode, null pointers and identical outputs fail without writing.
- Call `scene_cpu_run_all(job, context)` from ordinary BSP context with interrupts
  enabled. Each online processor invokes `job(index, context)` once, including
  on a single CPU. Null jobs, nested calls, AP submissions and calls with IF
  clear return `false`. All callback writes are visible on successful return
  and the BSP caller's preemption depth is restored. Jobs must be bounded.
  Failure to join within three seconds after the BSP finishes its work panics.

## Callback constraints

Use disjoint data or explicit synchronization. Keep context and referenced
objects live through return. Jobs can use [physical frames](physical.md),
[heap and slabs](heap.md) and [shared high-half mappings](paging.md).
A checked `scene_space_read` from an explicit space is allowed if the caller
keeps it alive. Never dereference user pointers, switch or mutate private
spaces, block, schedule, call BSP-only services or submit work while holding
the memory lock. Preserve IF and restore it after any brief critical section.
Cancellation is unavailable. See [desktop presentation](desktop.md) for a user.
