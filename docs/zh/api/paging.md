# 分页与权限查询

`scene/paging.h` 操作四级页表。以下接口只处理 4 KiB 页，返回
布尔结果。引导层先调用 `scene_paging_init(hhdm_offset)` 并通过
`scene_paging_take_ownership()` 接管页表。后续操作在普通内核上下文中使用，
单次操作持有跨核内存锁并排除 BSP 工作线程抢占。多个调用组成的事务及
物理页生命周期由调用方管理。AP 仅可修改高半区共享映射。撤销映射后等待
全部在线处理器确认失效才归还表页。BSP 负责私有映射的修改。每核可独立激活
或退出已固定的私有根，调度器在恢复内核根并离开旧栈后才将进程交给下一核。
[并行任务](cpu.md)可显式读取调用方保证存活的私有空间。

| 接口 | 契约 |
| --- | --- |
| `scene_paging_map(va, pa, flags)` | 映射调用方提供的物理页。两个地址必须页对齐，禁止覆盖现存叶项 |
| `scene_paging_map_new(va, flags)` | 申请并清零一个物理页，再映射。失败归还本次申请的数据页 |
| `scene_paging_unmap(va, pa_out)` | 移除对齐的叶映射，可选输出原物理页基址。调用方确认无其他使用者后释放物理页 |
| `scene_paging_translate(va, pa_out)` | 从页内任意地址查询含偏移的物理地址。输出必填 |
| `scene_paging_query_flags(va, flags_out)` | 从页内任意地址查询四级合并权限，输出类型为 `uint64_t *`。输出必填 |

查询失败时保留原输出。未初始化、非规范地址、缺失映射和经过巨页的路径均失败。
查询仅返回瞬时页表信息，不持有页面。修改映射要求已经接管页表。
移除最后一项时，动态建立的空中间表会被回收。启动时克隆的表可能存在别名，
始终保留。`scene_paging_owned_table_count()` 统计当前持有的表页，含全部根、
克隆表和运行时中间表。共享表仅计一次，不计数据页，接管前为零。

`SCENE_PAGE_DEVICE` 仅用于高半内核 NX 映射，须提供按页对齐且在 CPU 物理地址宽度内的设备地址，
拒绝 USER、EXECUTABLE 和 map_new。4 KiB 叶项 PWT 与 PCD 选择 Limine 的 PAT[3] UC，
查询可读回该标志。调用方先核对设备区间并避免缓存别名，见 [PCI](pci.md)。

标志可按位组合，未知位会使映射失败。所有层均允许写才返回
`SCENE_PAGE_WRITABLE`，均允许用户访问才返回 `SCENE_PAGE_USER`，均未设置 NX
才返回 `SCENE_PAGE_EXECUTABLE`。默认映射是内核只读数据页。权限查询不判断
实际指令、处理器控制位或对同一物理页的其他映射。

用户映射只允许低半区，单个用户叶项不能同时可写和可执行。若已有上级项
仅供内核使用，映射用户页会失败。内核调用方仍须保证物理页归属和别名安全。
[Ring 3 专项](../development/ring3.md)验证这些边界。

## 私有地址空间

`scene/address_space.h` 使用单调分配的 `scene_space_id`，0 表示内核根。
普通上下文开启 IF 后调用。只有 `scene_space_current()` 允许在关中断时查询。
私有根只继承高半内核映射。上面的 translate、query_flags 和 root 观察当前根。
运行于私有根时，通用 map、map_new 和 unmap 仅允许修改共享高半区。

| 接口 | 契约 |
| --- | --- |
| `scene_space_create(id_out)` | 创建空的私有低半区，失败保留原输出 |
| `scene_space_destroy(id)` | 销毁私有根及独占的中间表和数据页。内核根、无效 ID、当前根以及仍有线程引用的根均拒绝 |
| `scene_space_current()` | 返回当前地址空间 ID |
| `scene_space_map(id, va, flags, data, size)` | 页对齐、非零的用户低半区地址，必须含 USER。分配清零页并在发布前从内核缓冲区复制 0 到 4096 字节 |
| `scene_space_seal(id, va, executable)` | BSP 将可写不可执行的用户页单向转为只读或读执行，逐页通知各核失效。匿名区边界由上层检查 |
| `scene_space_unmap(id, va)` | 移除并释放用户数据页，逐级回收空的私有中间表 |
| `scene_space_query(id, va, physical, flags)` | 查询含偏移的物理地址与有效标志，两个输出必须非空且分离，失败保持原值 |
| `scene_space_read(id, va, buffer, size)` | 从指定空间读入内核缓冲区 |
| `scene_space_write(id, va, buffer, size)` | 从内核缓冲区写入指定空间，整段都必须允许用户写 |

AP 可在当前已固定的私有根上执行 `scene_space_write`，禁止写入其他私有空间。
没有进程上下文的并行任务仅可读取。BSP 仍可向显式指定的用户空间复制。

复制前先验证整个范围和各页权限，失败不会部分写入。调用方提供可信、已映射、
不与用户范围别名的高半内核缓冲区。可跨页，不切换当前根。每次复制期间禁止
线程抢占，调用方应控制长度。线程持有的引用保护地址空间本身，单页映射的
变更仍需调用方协调。见[内核线程](kernel-threads.md)。

[匿名区](process.md)按进程记录页对齐的长度。内核从 1 TiB 开始查找稀疏虚拟槽，
只对实际申请部分提交页面。每页映射时持有内存锁，检查剩余物理页足以容纳
一个叶页、最多三级新表和 1024 页余量。该余量仅约束新匿名映射。
页间允许抢占。当前单线程进程独占修改权，完整成功后才发布基址和扣减额度。
失败时反向撤销本次已映射前缀，遇到已有映像则尝试下一槽。
