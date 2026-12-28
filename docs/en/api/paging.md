# Paging and permission queries

`scene/paging.h` operates on the current BSP's four-level tables. The following
Boolean operations handle 4 KiB pages. Boot calls `scene_paging_init(hhdm_offset)`
and `scene_paging_take_ownership()` first. Use ordinary kernel context. Each
operation excludes worker preemption. Callers manage multi-call transactions
and physical page lifetimes.

| Interface | Contract |
| --- | --- |
| `scene_paging_map(va, pa, flags)` | Map a caller-supplied physical page. Both addresses must be aligned. Existing leaves cannot be replaced |
| `scene_paging_map_new(va, flags)` | Allocate and zero a physical page before mapping. Failure releases the new data page |
| `scene_paging_unmap(va, pa_out)` | Remove an aligned leaf and optionally return the old physical base. The caller frees the frame once all users release it |
| `scene_paging_translate(va, pa_out)` | Translate any byte address, including its page offset. Output is required |
| `scene_paging_query_flags(va, flags_out)` | Query permissions across four levels for any byte address. Requires a `uint64_t *` output |

Failed queries preserve the output. Uninitialized tables, noncanonical addresses,
missing entries and huge pages fail. A snapshot does not pin a page. Intermediate
page tables are retained.

Combine flags with bitwise OR. Unknown bits reject a mapping. Queries report
`SCENE_PAGE_WRITABLE` when every level permits writes, `SCENE_PAGE_USER` when
every level permits user access, and `SCENE_PAGE_EXECUTABLE` when all levels
clear NX. The default leaf holds supervisor read-only data. Queries do not
evaluate instructions, CPU control bits or other aliases of a physical page.

User mappings require lower-half addresses. A single user leaf cannot combine
write and execute permissions. An existing supervisor-only ancestor rejects
user mappings. Kernel callers remain responsible for frame ownership and alias
control. Process address spaces are still shared. See the [Ring 3 test](../development/ring3.md).
