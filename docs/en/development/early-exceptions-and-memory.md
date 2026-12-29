# Early exceptions and physical memory

## Descriptor tables

SceneOS installs its own GDT after boot: null, 64-bit kernel code, kernel data,
and a 16-byte TSS descriptor. Code and data descriptor accessed bits are
preset. The TSS descriptor resides in a writable GDT because `LTR` changes an
available TSS descriptor to the busy state.

The TSS starts with a dedicated 32 KiB Ring 0 entry stack and four 16 KiB IST stacks. Double fault
uses IST1, NMI uses IST2, machine check uses IST3, and exception self-tests may
temporarily use IST4. The I/O bitmap offset is placed after the TSS, so user
mode currently has no direct port-I/O permission.

The IDT currently covers vectors 0–31. NASM entries normalise stack layouts
with and without hardware error codes, save general-purpose registers, and
pass a `scene_exception_frame` to the C dispatcher. The current policy reports
the vector, error code, RIP, RFLAGS, and IST index, then halts. With IF clear,
each switch writes the incoming worker stack top to `RSP0` or restores the
dedicated bootstrap entry stack. Ordinary Ring 0 IRQs keep the interrupted
kernel stack. IST assignments stay unchanged. The [Ring 3 test](ring3.md)
installs a separate test gate and resumes only expected user page faults.
Normal builds isolate synchronous user faults and halt on kernel faults.

## Early physical page allocator

The boot adapter copies only Limine usable regions. Initialization rounds
inward to 4 KiB, skips empty regions and checks overflow, managed region
overlap and HHDM bounds before writing any bitmaps. [Physical exclusions](../api/physical.md)
round outward and include the first 1 MiB. Each bitmap occupies the first
gap large enough to hold it outside the exclusions. Four bits per frame
describe 8192 frames per metadata page. Holes need no global bitmap.
Regions without space for metadata plus usable pages remain excluded.

Run search starts at a hint, wraps and aligns absolute frame numbers. It
skips past the first occupied page on conflict. Distinct states identify a
head, body, tail or single page. Release and runtime exclusion validate the
whole span first. `--physical` checks sentinels in excluded pages, exhausts
real free memory, leaves one available run, fragments it with a reservation
and verifies final counts. `--thread-preempt` checks two workers' runs and
mappings for overlap across preemption points.

## Paging

The paging module reads the active CR3 and accesses Limine-created four-level
tables through the HHDM. New mappings allocate and clear intermediate tables
on demand, support supervisor/user, writable, and executable flags, and mark
data pages NX by default. The interface rejects non-canonical or unaligned
addresses, huge intermediate entries, and replacement of existing leaves; it
executes `invlpg` after a successful mapping.
User leaves are confined to the lower half and cannot combine write and execute
permissions. Mapping one never widens an existing supervisor branch. The
[paging API](../api/paging.md) reports permissions across all four levels.

During initialization SceneOS recursively clones all present four-level table
structures, preserves leaf physical mappings and huge pages, then loads a new
CR3. Clone records preserve aliases and avoid cycles from recursive mappings.
Subsequent mappings modify only SceneOS-owned tables.

Software bit 9 on non-leaf links identifies dynamically created tables. Boot
cloning clears it and rolls back all allocated pages on failure. Removing a
4 KiB leaf unlinks empty dynamic tables from the bottom up, including all
private copies of a shared PML4 link. Each CPU switches roots without retaining
old PCID translations. After unlinking, `invlpg` precedes table frame release.
The caller owns the returned data page. See the paging and invalidation
chapters of [Intel SDM Volume 3](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).
Both user and kernel unmaps wait for remote invalidations. Huge-page splitting
remains future work.

## Private address spaces

The first 256 entries in a new root start empty. The top 256 share existing
kernel branches with the top-level user bit clear. New kernel branches propagate
to all live roots. Each private data page is exclusively owned, zeroed and
initialized through the physical direct map. Publish the first missing link
only after allocating the entire path. Failure unwinds in reverse. Removing
a leaf prunes empty private tables. Destruction walks only the lower half and
releases the root itself.

Workers pin their spaces from creation through explicit reaping. The switch
runs with IF clear and only reloads CR3 when the root changes. Cross-space
copies use the HHDM, checking full ranges, effective user access and destination
write permissions before a second pass copies bytes. Both passes share one
non-preemptible region.

`--address-space` checks rollback at each allocation, cross-page copies,
different frames at identical addresses, later kernel mappings, wait and PIT
resumption, shared references and free page balances. It counts tables for
adjacent leaves and across 2 MiB and 1 GiB boundaries, verifies link removal
in each root and remaps on a private root. This test uses Ring 0
workers to isolate memory and scheduling behavior. See the [paging API](../api/paging.md).

## Early kernel heap

The [kernel heap](../api/heap.md) starts at `0xffffc00000000000` with 16 MiB
capacity. It first tries splitting interior holes, then computes exact pages
from the last block, alignment and size. The end and list change only after
all new pages are mapped. Release looks up exact user addresses in the list
and coalesces both ways. The implicit free suffix needs no header page.

`--heap` occupies a page in the third leaf table to force rollback of new
mappings in the first two tables. It checks the original mapping and live
payloads, a header across pages, alignment, release, reuse and full capacity.
Each group must restore committed, free and table page counts and allocated
bytes. Memory poisoning remains future work.

Page-fault diagnostics report the error code, RIP, RFLAGS, CR2, access type,
and user/supervisor privilege.

## Slab caches

Process records and regular open file descriptions use separate typed caches.
Each slab uses a dedicated frame state and the kernel direct map. Its header
contains a slot bitmap. Allocation prefers partially occupied pages and zeros
each object on reuse. Release finds the page through the cache's own lists
and validates the slot before modifying state. Full pages rejoin the partial
list on release. Empty pages return immediately. Console objects stay static.
Both endpoints of a pipe remain embedded in the same heap allocation.

`--heap` exercises 1050 small objects across three pages, multiple bitmap
words, full-page reuse and out-of-order frees. `--physical` checks exhaustion.
`--thread-preempt` shares a cache between two preempted workers. `--files`
and `--shell` check that no process or file objects remain after reaping init.

## BSP scheduling exclusion

After thread initialization, physical page allocation and release, 4 KiB
map/map-new/unmap/translate and heap allocation and release each exclude
worker preemption. Heap growth includes the nested mapping and bitmap work.
Only the outermost call acquires a level. A caller already in a region keeps
its depth, and the scheduler's IF-clear paths retain IF. Boot initialization
remains serial. Never use these services from IRQ, NMI or exception handlers.

An outermost leave can switch workers before the API returns. A translation
is a snapshot. Callers must coordinate shared address ownership and the
lifetime of a block or mapping across multiple operations. Large allocations
can delay worker scheduling while PIT ticks continue.

## Concurrent allocation and TLB shootdowns

After [CPU startup](../api/cpu.md), one ticket lock serializes memory operations.
Only outermost entry takes a ticket. Each CPU tracks nesting separately. BSP and AP
workers exclude preemption before taking their CPU index and restore it after
unlock. Synchronous jobs cannot migrate. Vector 50 also supports
[dispatch and joins](kernel-threads.md).

When removing a kernel mapping, the lock owner invalidates locally and uses
the xAPIC ICR to send vector 49 to each peer. Each CPU has at most one pending
address. After `invlpg` the handler clears the request with release ordering.
The sender observes completion with acquire ordering. An IF-clear lock waiter
polls the same request to prevent deadlock. Missing acknowledgment after
three seconds halts the kernel before frame reuse. For IPI delivery see
[Intel SDM Volume 3A, chapter 12](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf#page=411).

`--smp` checks separate stacks and a common root. Each CPU allocates, checks
peer sentinels and frees another CPU's allocations with interrupts disabled
for 16 rounds. A second test alternates two frames at the same address. All
CPUs read it and take turns unmapping it. Physical, heap, slab and table
counts must recover. The ordinary desktop partitions large rectangles into
disjoint row ranges, reads a pinned source space through checked copies and
joins after framebuffer writes.

## Validation

```text
python tools/scenectl.py smoke
python tools/scenectl.py smoke --exception
python tools/scenectl.py smoke --page-fault
python tools/scenectl.py smoke --threads --timeout 15
python tools/scenectl.py smoke --thread-preempt --timeout 15
```

These commands use QEMU UEFI virtual FAT media without an ISO tool. The normal
test validates paging, the multi-page heap, and boot completion. The exception
test triggers `int3`; the page-fault test writes an unmapped address to verify
the hardware-error-code entry and CR2 diagnostics.

The [thread tests](kernel-threads.md) read `RSP0` from the TSS and check the
worker stack top and restored bootstrap value. The separate `--ring3` test
checks hardware privilege transitions.

With a one-tick slice two workers each run eight rounds, retaining physical
frames, freshly zeroed mappings and aligned cross-page heap blocks across
switches. They check non-overlap, data sentinels, rejection of a duplicate
mapping and cleanup. Stack and scratch tables and extra heap pages must all
be released. The test also checks error exits
and preservation of an existing exclusion level.
