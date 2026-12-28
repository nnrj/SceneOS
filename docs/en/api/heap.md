# Kernel heap

Kernel header `<scene/heap.h>`. This shared high-half allocator supplies
virtually contiguous bytes. For contiguous physical frames use the
[physical allocator](physical.md).

- Call `scene_heap_init()` serially after paging initialization. It maps four
  initial pages and rejects reinitialization after success.
- `scene_heap_allocate(size, alignment)` requests a nonzero size and power-of-two
  alignment in bytes. The returned block may contain old data. Invalid inputs,
  insufficient space and mapping failures return null. A failed growth attempt
  rolls back all of its new mappings and preserves earlier blocks and mappings.
- `scene_heap_free(ptr)` accepts only the exact start of a live allocation and
  returns `true` on success. Null, interior addresses and repeats before reuse
  return `false`. Released pointers become invalid. Whole free tail pages
  may be unmapped immediately.
- `scene_heap_committed_pages()` counts currently mapped heap pages.
  `scene_heap_allocated_bytes()` counts occupied block bytes including padding
  and unsplittable remainders, excluding headers. Reads are separate samples.

The heap owns `SCENE_HEAP_CAPACITY` bytes starting at `SCENE_HEAP_BASE`.
Other modules must keep this range free. Capacity is 16 MiB including metadata.
The minimum is `SCENE_HEAP_INITIAL_PAGES` pages. A [different CPU](cpu.md)
may release an object after ownership transfer. Each operation holds the
memory lock, excludes BSP preemption and preserves protection depth and interrupt
state. Callers coordinate shared object lifetimes. Interrupt, NMI and exception
handlers must not call this allocator.

## Fixed-size objects

Header `<scene/slab.h>`. Initialize a cache at a stable address, for example
`static struct scene_slab_cache tasks = SCENE_SLAB_CACHE(struct task);`.
Use one type per cache. Do not copy a live cache, modify its fields or destroy
it before releasing every object.

- `scene_slab_allocate(&tasks)` returns a zeroed object with its type alignment.
  The object and page header must fit a 4 KiB page. Invalid size or alignment,
  insufficient space and frame exhaustion return null.
- `scene_slab_free(&tasks, object)` checks the exact start, cache membership and
  live bit. Success returns `true`. Releasing the last object returns the entire
  page immediately. The cache can be used again.
- `scene_slab_stats()` snapshots active `pages` and live `objects` across all
  caches. These counts are separate from heap usage. Call context and
  concurrency limits are the same as for the heap.
