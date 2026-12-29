# 处理器与并行任务

头文件 `<scene/cpu.h>`。引导处理器（BSP）管理进程和设备中断。
辅助处理器（AP）可执行同步任务和[可抢占内核线程](kernel-threads.md)。
调度器还允许[用户进程](process.md)在 BSP 与可抢占 AP 之间迁移。热插拔仍待实现。

- `scene_cpu_init(info)` 由 BSP 在线程、时钟和分页初始化后、开中断时调用一次。
  AP 使用独立执行栈、GDT、TSS、异常栈和本地 APIC，共享内核根与 IDT，按核选择当前 CR3。
  启动失败返回 `false`，调用方必须终止启动，防止误用部分上线的 CPU。
- `scene_cpu_count()` 返回在线处理器数，范围为 1 到 8。
  `scene_cpu_current()` 返回连续的内核索引，BSP 为 0。它与硬件 APIC ID 分开。
- `scene_cpu_identity(index, &apic_id, &acpi_uid)` 返回在线 xAPIC 处理器的硬件 ID
  和固件 UID。未上线、越界、PIC 模式、空指针或两个输出相同均失败，保留原输出。
- `scene_cpu_run_all(job, context)` 仅供开中断的 BSP 普通上下文调用。
  每个在线处理器调用一次 `job(index, context)`。单核也执行一次。
  空函数、嵌套调用、AP 发起和关中断发起均返回 `false`。
  成功时所有回调写入在函数返回前可见，BSP 调用方的抢占深度恢复。
  回调必须有界，BSP 完成本地工作后三秒内未能汇合会触发 panic。

## 回调约束

使用每核独占的数据或明确同步。上下文与引用的对象必须存活到返回。回调可用
[物理页](physical.md)、[堆和 slab](heap.md)以及[共享高半区映射](paging.md)。
允许在调用方保证存活时用 `scene_space_read` 从指定空间复制数据。
禁止直接解引用用户指针、切换或修改私有地址空间、阻塞、调度、调用仅限 BSP
的服务或持内存锁发起任务。回调保持 IF，必要的短临界区应保存并恢复原状态。
尚无任务取消。启动时使用此接口校准各 AP 时钟与定时器。
[桌面刷新](desktop.md)使用可抢占线程分块并等待回收。
