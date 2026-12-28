# 物理页分配

内核头文件 `<scene/physical.h>`。页长 `SCENE_PAGE_SIZE` 为 4096 字节。
所有地址都是物理字节地址。成功返回 `true`，分配失败保留调用方输出。
分配不清零，映射用户页前必须经分页层清零。先撤销使用者的映射，再释放页。

## 保留与初始化

- `scene_physical_reserve(base, length)` 永久排除与给定字节段相交的所有页。
  长度必须非零，末字节必须可表示。区间可重叠、跨空洞或完全在管理范围外。
  重复登记成功，已排除的部分不重复计数。
- 启动期在 `scene_physical_init(info)` 前登记，由引导线程串行调用。
  合并相交及相邻区间后最多 `SCENE_PHYSICAL_EARLY_RANGES` 段，含预登记的
  前 1 MiB。初始化按登记结果选择元数据位置，只接受一次成功初始化。
- 初始化后的登记直接操作各区域的状态表，遇到元数据或在用页则整段失败。
  不能靠登记获取设备内存的访问权或撤销既有映射。没有解除保留接口。

## 分配与释放

- `scene_physical_allocate_contiguous(count, alignment_pages, &address)`
  在同一可用区域申请非零页数。对齐单位为物理页，须为可换算成字节的
  2 的幂。例子中 `count = 512`、`alignment_pages = 512` 得到 2 MiB
  对齐的 2 MiB 区间。页表仍可按 4 KiB 映射。
- `scene_physical_free_contiguous(address, count)` 仅接受原始起点与原页数。
  未对齐、重复释放、子区间、拼接相邻块都失败，原状态保持不变。
- `scene_physical_allocate(&address)` 等价于申请一页、按一页对齐。
  `scene_physical_free(address)` 等价于归还一页。

`scene_physical_free_pages()`、`scene_physical_metadata_pages()`、
`scene_physical_reserved_pages()` 分别统计已管理区域内的空闲、分配表、
显式保留页数。完全排除或无法容纳分配表与可分配页的区域不计入统计。
运行时操作受[跨核锁及 BSP 抢占保护](cpu.md)，多次读取不组成原子快照。禁止在中断、
NMI 或异常处理程序中分配、保留和释放。
