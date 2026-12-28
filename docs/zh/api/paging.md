# 分页与权限查询

`scene/paging.h` 操作当前 BSP 的四级页表。以下接口只处理 4 KiB 页，返回
布尔结果。引导层先调用 `scene_paging_init(hhdm_offset)` 并通过
`scene_paging_take_ownership()` 接管页表。后续操作在普通内核上下文中使用，
单次操作排除工作线程抢占。多个调用组成的事务及物理页生命周期由调用方管理。

| 接口 | 契约 |
| --- | --- |
| `scene_paging_map(va, pa, flags)` | 映射调用方提供的物理页。两个地址必须页对齐，禁止覆盖现存叶项 |
| `scene_paging_map_new(va, flags)` | 申请并清零一个物理页，再映射。失败归还本次申请的数据页 |
| `scene_paging_unmap(va, pa_out)` | 移除对齐的叶映射，可选输出原物理页基址。调用方确认无其他使用者后释放物理页 |
| `scene_paging_translate(va, pa_out)` | 从页内任意地址查询含偏移的物理地址。输出必填 |
| `scene_paging_query_flags(va, flags_out)` | 从页内任意地址查询四级合并权限，输出类型为 `uint64_t *`。输出必填 |

查询失败时保留原输出。未初始化、非规范地址、缺失映射和经过巨页的路径均失败。
查询仅返回瞬时页表信息，不持有页面。中间页表仍会保留。

标志可按位组合，未知位会使映射失败。所有层均允许写才返回
`SCENE_PAGE_WRITABLE`，均允许用户访问才返回 `SCENE_PAGE_USER`，均未设置 NX
才返回 `SCENE_PAGE_EXECUTABLE`。默认映射是内核只读数据页。权限查询不判断
实际指令、处理器控制位或对同一物理页的其他映射。

用户映射只允许低半区，单个用户叶项不能同时可写和可执行。若已有上级项
仅供内核使用，映射用户页会失败。内核调用方仍须保证物理页归属和别名安全。
当前没有独立的进程地址空间。[Ring 3 专项](../development/ring3.md)验证这些边界。
