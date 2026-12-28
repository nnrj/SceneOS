# Physical pages

Kernel header `<scene/physical.h>`. The page size `SCENE_PAGE_SIZE` is 4096 bytes.
Addresses are physical byte addresses. Success returns `true`. Failed allocation
leaves the output untouched. Allocation does not clear contents. Zero frames
through the paging layer before user exposure and unmap clients before release.

## Reservations and initialization

- `scene_physical_reserve(base, length)` permanently excludes every frame
  touched by the byte range. Length must be nonzero and the last byte must fit.
  Spans may overlap, cross holes or fall outside managed RAM. Repeating an
  exclusion succeeds without double counting.
- The bootstrap thread may register ranges before `scene_physical_init(info)`.
  At most `SCENE_PHYSICAL_EARLY_RANGES` spans remain after coalescing overlapping
  or adjacent ranges, including the initial low 1 MiB exclusion. Initialization
  places metadata around these ranges and succeeds only once.
- After initialization registration updates frame states directly. The whole
  request fails on a metadata or live page. Registration grants no device
  access and revokes no mappings. There is no unreserve operation.

## Allocation and release

- `scene_physical_allocate_contiguous(count, alignment_pages, &address)`
  requires a nonzero count in a single usable region. Alignment in physical
  frames must be a power of two representable in bytes. Passing 512 for both
  count and alignment allocates 2 MiB aligned to 2 MiB. Mappings can still
  use 4 KiB pages.
- `scene_physical_free_contiguous(address, count)` accepts the exact original
  start and count only. Unaligned, duplicate, partial and combined adjacent
  releases fail without changing state.
- `scene_physical_allocate(&address)` requests one page aligned to one page.
  `scene_physical_free(address)` returns one page.

`scene_physical_free_pages()`, `scene_physical_metadata_pages()` and
`scene_physical_reserved_pages()` count free, bitmap and explicitly excluded
frames within managed regions. Fully excluded regions and those unable to
hold metadata plus usable pages are omitted. Runtime operations hold the
[cross-CPU lock](cpu.md) and exclude BSP preemption. Separate reads do
not form an atomic snapshot. Never allocate,
reserve or free in interrupt, NMI or exception handlers.
