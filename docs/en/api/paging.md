# Paging and permission queries

`scene/paging.h` operates on four-level tables. The following
Boolean operations handle 4 KiB pages. Boot calls `scene_paging_init(hhdm_offset)`
and `scene_paging_take_ownership()` first. Use ordinary kernel context. Each
operation holds the memory lock and excludes BSP preemption. Callers manage
multi-call transactions and physical page lifetimes. APs may change shared
high-half mappings only. All unmaps wait for invalidation acknowledgments
from every online CPU before releasing tables. The BSP edits private mappings.
Each CPU can activate a pinned private root. Handoffs restore the kernel
root and leave the old stack before the receiving CPU can use the process. [Parallel jobs](cpu.md) can read an explicit private space
kept live by the caller.

| Interface | Contract |
| --- | --- |
| `scene_paging_map(va, pa, flags)` | Map a caller-supplied physical page. Both addresses must be aligned. Existing leaves cannot be replaced |
| `scene_paging_map_new(va, flags)` | Allocate and zero a physical page before mapping. Failure releases the new data page |
| `scene_paging_unmap(va, pa_out)` | Remove an aligned leaf and optionally return the old physical base. The caller frees the frame once all users release it |
| `scene_paging_translate(va, pa_out)` | Translate any byte address, including its page offset. Output is required |
| `scene_paging_query_flags(va, flags_out)` | Query permissions across four levels for any byte address. Requires a `uint64_t *` output |

Failed queries preserve the output. Uninitialized tables, noncanonical addresses,
missing entries and huge pages fail. A snapshot does not pin a page. Changes
require ownership. The last unmap prunes empty dynamic intermediate tables.
Boot clones stay pinned because they can have aliases.
`scene_paging_owned_table_count()` reports live table frames across all roots,
including root pages, clones and dynamic tables. It counts shared tables once,
excludes data pages and returns zero before takeover.

`SCENE_PAGE_DEVICE` requires a higher-half supervisor NX mapping and an aligned
physical device address within CPU address width. USER, EXECUTABLE and map_new
are rejected. PWT and PCD in a 4 KiB leaf select Limine PAT[3] UC. Queries
report the flag. Validate the device span first and avoid cache aliases.
See [PCI](pci.md).

Combine flags with bitwise OR. Unknown bits reject a mapping. Queries report
`SCENE_PAGE_WRITABLE` when every level permits writes, `SCENE_PAGE_USER` when
every level permits user access, and `SCENE_PAGE_EXECUTABLE` when all levels
clear NX. The default leaf holds supervisor read-only data. Queries do not
evaluate instructions, CPU control bits or other aliases of a physical page.

User mappings require lower-half addresses. A single user leaf cannot combine
write and execute permissions. An existing supervisor-only ancestor rejects
user mappings. Kernel callers remain responsible for frame ownership and alias
control. See the [Ring 3 test](../development/ring3.md).

## Private address spaces

`scene/address_space.h` uses monotonic `scene_space_id` values. Zero identifies
the kernel root. Use ordinary context with IF set. Only `scene_space_current()`
permits IF clear. Private roots inherit only higher-half kernel mappings.
Translate, query_flags and root above observe the active root. While a private
root runs, generic map, map_new and unmap may only modify the shared higher half.

| Interface | Contract |
| --- | --- |
| `scene_space_create(id_out)` | Create an empty private lower half. Failure preserves the output |
| `scene_space_destroy(id)` | Release the root, owned tables and leaves. Reject the kernel root, invalid IDs, active or pinned roots |
| `scene_space_current()` | Return the active space ID |
| `scene_space_map(id, va, flags, data, size)` | Require a nonzero aligned lower-half user address and USER. Allocate a zeroed page and copy 0 to 4096 bytes from kernel memory before publishing it |
| `scene_space_seal(id, va, executable)` | BSP changes a user RW/NX leaf once to R or RX and invalidates it across CPUs. The caller checks allocation boundaries |
| `scene_space_unmap(id, va)` | Remove and free a user page and prune empty private tables |
| `scene_space_query(id, va, physical, flags)` | Get the physical byte address and effective flags. Both outputs must be distinct and non-null. Failure preserves them |
| `scene_space_read(id, va, buffer, size)` | Copy from the specified space to a kernel buffer |
| `scene_space_write(id, va, buffer, size)` | Copy from the kernel to a fully writable user range |

An AP can use `scene_space_write` only on its currently pinned private
root. Jobs without a process can read only. The BSP can still write an
explicit user space.

Copies check the complete range and permissions before transferring bytes.
Failure leaves the destination untouched. Callers supply a trusted, mapped
higher-half buffer with no alias of the user range. Copies can span pages
without switching roots. Keep requests bounded since each copy excludes worker
preemption. Thread pins protect space lifetime. Callers coordinate changes to
individual mappings. See [kernel threads](kernel-threads.md).

[Anonymous regions](process.md) track page-rounded lengths per process.
Sparse slots start at 1 TiB. Only requested pages are committed. The memory
lock covers each install and checks for one leaf, up to three new tables and
1024 spare frames. This headroom applies only to anonymous requests. Pages
can be preempted between installs. The single process thread owns changes
and publishes the base and charge only on complete success. On failure it
unmaps the newly installed prefix in reverse and tries the next slot on
image collisions.
