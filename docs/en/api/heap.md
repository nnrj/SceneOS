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
The minimum is `SCENE_HEAP_INITIAL_PAGES` pages. Each operation excludes BSP
worker preemption and preserves the caller's protection depth and interrupt
state. Callers coordinate shared object lifetimes. Interrupt, NMI and exception
handlers must not call this allocator.
