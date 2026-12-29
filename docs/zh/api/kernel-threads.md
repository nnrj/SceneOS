# 内核线程接口

`scene/thread.h` 提供尚未稳定的内核内部 API，供共享高半内核映射的 BSP 与 AP 线程使用。
创建、yield、wait、exit、reap 和初始化必须在普通上下文且 IF 开启时
调用。无效调用返回 false 或 `SCENE_WAIT_INVALID`，无效 exit 则 panic。禁止在 NMI/异常中调用。

BSP 初始化要求 x87、MMX、FXSR、SSE 和 SSE2。每条线程有独立的浮点现场。
内核 C、IRQ 和同步 AP 任务只使用通用寄存器，避免改写被中断的用户现场。
切换还保留 FS、GS 选择子和基址。内核代码不可依赖用户 TLS。

## 跨核内核线程

- `scene_thread_parallel_cpus()` 返回可调度的 AP 位图。位号是[在线 CPU 索引](cpu.md)，
  位 0 保留。未初始化、单核及 PIC 启动时为零。
- `scene_thread_create_parallel(entry, context, priority, affinity, id)` 由 BSP
  在开启抢占后提交。掩码须为可调度位图的非空子集。沿用 32 个工作槽位总上限、
  保护栈和独立浮点上下文。ID 在进入就绪队列前写回，线程可能在创建函数返回前运行。
  入口使用内核地址空间，允许执行受保护的内存操作、读取时间、查询自身 ID、
  嵌套禁止抢占、yield、调整自身亲和性及退出。调用方为共享数据提供同步。
- `scene_thread_set_affinity(mask)` 由可调度的 AP 线程调用。排除本核时立即切回调度栈，
  在允许的核上恢复后返回。禁止抢占期间或掩码无效时失败且保持原设置。
- `scene_thread_get_parallel_info(id, out)` 由 BSP 读取亲和性、最近一次执行核（初始为 0）、
  调度、迁移、定时抢占、延后抢占和看门狗记录。计数在切回调度栈后更新。
  BSP 仍可查常规线程快照、改优先级和回收。普通 BSP 工作线程可等待 AP 退出。
- `scene_thread_parallel_for(work, context)` 从可调度的普通 BSP 工作线程发起。
  每个在线索引对应一个分块。调用线程执行分块 0，其他分块各自绑定同号 AP。
  无法创建的分块在 BSP 补做。完成所有分块并回收后返回实际参与核数。
  调用环境或函数无效时返回 0。分块不得释放传入的上下文。

BSP 与 AP 工作线程可以在同一队列等待、休眠、唤醒和取消等待。
[块请求与 FAT32 文件读写](storage.md)可在任意工作核发起。
进程生命周期、路径管理、设备控制和线程创建及回收仍归 BSP。AP 同步任务无当前线程，
执行期间 `scene_thread_current()` 返回 0。AP 线程不要跨可抢占点缓存当前核索引。

[用户进程](process.md)的线程可跨核运行。`scene_thread_preemption_get_info` 的
`user_exports` 和 `user_returns` 分别累计交给 AP 与回到 BSP 的次数。
回到 BSP 时汇总 AP 定时抢占次数 `user_ap_slices`、AP 间迁移次数
`user_ap_migrations` 和使用过的 AP 掩码 `user_cpu_mask`。掩码不含 BSP。

## BSP 接口与通用操作

| 接口 | 契约 |
| --- | --- |
| `scene_thread_init()` | 页表已由内核接管、已启用中断后调用一次；启动线程 ID 为 1，不分配工作栈；重复调用失败 |
| `scene_thread_create(entry, context, id)` | 创建 READY 工作线程，按需扩至 32 个。空入口/输出、达到上限或分配失败返回 false 且不修改输出 ID。context 可为空，由调用方持有 |
| `scene_thread_create_with_priority(entry, context, priority, id)` | 与 create 相同，发布 ID 前设好优先级。非法等级也会失败且保留原输出 |
| `scene_thread_create_in_space(space, entry, context, priority, id)` | 选择[地址空间](paging.md)执行内核入口，持有引用直到 reap。0 选择内核根。普通创建接口总是选择内核根 |
| `scene_thread_set_priority(id, priority)` | IF 开启的普通上下文可设置 READY、RUNNING、BLOCKED 工作线程。无效等级或目标返回 false，不触发调度、唤醒或等待队列重排 |
| `scene_thread_yield()` | 主动轮转到下一个 READY 线程，返回时继续原调用；没有其他候选者也返回 true；初始化前或 IF 关闭时返回 false |
| `scene_thread_idle_once()` | 仅初始化后、IF 开启的启动线程可调用，不可递归。无效上下文返回 `SCENE_IDLE_INVALID`。跳过硬件等待时返回 `SCENE_IDLE_ACTIVE`，中断等待返回时为 `SCENE_IDLE_WOKE` |
| `scene_thread_exit()` | 不返回；只允许工作线程调用，入口自然返回也会退出；标记 EXITED 并保留栈和槽位 |
| `scene_thread_reap(id)` | 非阻塞回收无 join 持有且不属于进程的已退出工作线程，释放栈页和槽位 |
| `scene_thread_sleep_until(deadline_ns)` | 工作线程睡到单调纳秒截止时间，已到期或正常醒来返回 SATISFIED。拒绝无限截止值 |
| `scene_thread_join_until(id, deadline_ns)` | 等待并回收其他内核工作线程。允许无限等待。目标已退出时即使截止为零也可成功 |
| `scene_thread_join(id)` | 无限等待，成功回收返回 true |
| `scene_thread_get_info(id, info)` | 复制当前快照；无效 ID、空输出或未初始化时失败且不修改输出；保留调用时 IF |
| `scene_thread_current()` | 当前线程 ID，初始化前为 0 |
| `scene_thread_preempt_disable()` | 当前线程进入一层不可抢占区，深度已达 UINT32_MAX 时失败 |
| `scene_thread_preempt_enable()` | 当前线程退出一层不可抢占区，深度已为 0 时失败 |
| `scene_thread_preempt_depth()` | 查询当前线程嵌套深度，初始化前为 0，保留 IF |
| `scene_thread_use_local_timer(enable)` | 在抢占已停止、无工作线程且未进入 idle 时由可调度的启动线程切换。启用需已校准、空闲的本地定时器。重复选择失败 |
| `scene_thread_uses_local_timer()` | 是否由本地定时器驱动。看门狗回退后为 false |
| `scene_thread_preemption_start(quantum_ticks)` | 允许按所选定时器的周期事件抢占，成功重置统计。零时间片、PIT 未配置、重复启动或调用环境不符均返回 false |
| `scene_thread_preemption_stop()` | 恢复协作模式，保留统计。未启动或调用环境不符返回 false |
| `scene_thread_preemption_get_info(info)` | 复制快照并保留 IF。未初始化或空目标返回 false，不修改输出 |
| `scene_thread_count()` | 已分配记录数，包含启动线程和退出未回收线程，初始化前为 0 |
| `scene_thread_worker_capacity()` | 已配置的工作槽位数，包含可用槽位，不含启动线程。初始化前为 0，随后为 8、16、24 或 32 |
| `scene_thread_wait(queue, condition, context)` | 仅工作线程可等待；条件检查与入队在 IF 关闭时原子完成，条件为真才返回 true；唤醒后会重检，条件仍为假就再次 BLOCKED |
| `scene_thread_wait_until(queue, condition, context, deadline_ns)` | 工作线程按绝对单调纳秒截止时间等待，返回 `enum scene_wait_result` |
| `scene_thread_cancel_wait(id)` | 仅取消目标 ID 当前已入队的等待。成功返回 true，失效 ID、已到期、未阻塞或重复取消返回 false。保留 IF，可在可屏蔽 IRQ 调用 |
| `scene_wait_queue_wake_one(queue)` | FIFO 解除一个等待，通知目标调度器；成功返回 true，空/无效队列或未初始化返回 false；可在可屏蔽 IRQ 中调用，不立即切换线程 |
| `scene_wait_queue_wake_all(queue)` | 解除所有当前等待并返回数量；无效/空队列返回 0；与 wake-one 相同的上下文规则 |
| `scene_wait_queue_pending(queue)` | 返回队列中仍链接的等待数，未初始化或无效队列为 0；已经 READY 的等待者不计入 |

初始容量为 `SCENE_THREAD_INITIAL_CAPACITY`，硬上限为 `SCENE_THREAD_CAPACITY`。
优先复用已有空槽，用满后按组向内核堆申请。reap 释放连续空闲的扩展尾组。
当前容量不保证后续栈或记录分配一定成功。

`scene_thread_id` 为 64 位单调 ID，0 无效；复用槽位不会复用旧 ID，计数耗尽后
拒绝继续创建。`scene_thread_info` 包含 `id`、READY/RUNNING/BLOCKED/EXITED `state`、
`priority`、`stack_bottom` 和不包含的 `stack_top`。工作栈为 32 KiB，前后保护页不映射；
在 x86-64 上，架构层将当前工作线程的 `stack_top` 用于 TSS RSP0。
启动线程的执行栈和专用入口栈由外部管理，快照的两个界限均为 0。
快照不会延长线程生命周期，
调用方不得借其地址修改其他线程栈或把它当作稳定用户态 ABI。

`scene_thread_priority` 有 `SCENE_THREAD_PRIORITY_LOW`、`SCENE_THREAD_PRIORITY_NORMAL`
和 `SCENE_THREAD_PRIORITY_HIGH` 三级。普通 create 默认 NORMAL，启动线程固定显示 NORMAL，
独立于加权轮转。修改从下一次选择起生效，不更改本次时间片。同核持续 READY 的工作线程
按 1∶2∶4 分配调度机会。多核迁移后各核分别轮转。实际占用时间还取决于让出、阻塞和不可抢占区长度。

抢占默认关闭。启停仅允许启动线程在所有工作槽位已回收、IF 开启、保护深度为零、
空闲调用之外执行。`scene_preemption_info` 提供 `quantum_ticks`（停用时为 0）、
`timer_switches`（IRQ 返回处切换数）和 `deferred_switches`（最外层退出时切换数）。
启动线程仍需主动 idle 或 yield。每次选中工作线程时重新装满时间片。

进入与退出不可抢占区要求已初始化且 IF 开启的普通线程，失败返回 false 并保持深度不变。
深度非零时拒绝 yield、idle 和所有等待（包括已满足条件），不会调用条件或取走
输入。未配平就退出或从入口返回会 panic。区内仍可响应 IRQ、通知或取消其他等待。
共享 IRQ 数据仍需关中断保护。若区内时间片用完，最外层 enable 在返回前切换一次。

查询、唤醒与取消不会调度，可在 IF 关闭时调用，保留原 IF；其他修改接口要求 IF 开启。
`scene_wait_queue` 用 `{0}` 初始化，内部字段不可修改，活动队列不可复制或重置。
队列、条件函数及上下文在所有等待调用返回前必须保持有效，即使 pending 已为 0。
条件函数在关中断时执行，不得阻塞或开启中断；可在返回 true 时原子取得资源。
条件状态应先更新再唤醒；条件与 IRQ 共享时需用同一中断保护。启动线程不能 wait，
应反复调用 idle 或 yield，让被唤醒的工作线程获得执行机会。idle 需要可用的周期
中断源。每轮处理至多 32 个到期定时器，再调用 yield。硬件唤醒不保证一定有工作。

`scene/wait.h` 定义四种结果，前缀均为 `SCENE_WAIT_`。条件成立为 `SATISFIED`，
超时为 `TIMED_OUT`，被取消为 `CANCELLED`，无效调用或有限等待缺少时钟为
`INVALID`。首次先尝试条件，截止时间 0 可用来尝试一次。`SCENE_WAIT_FOREVER`
保留值为 `UINT64_MAX`。原 wait 使用无限等待，仅 `SATISFIED` 返回 true。
通知前排除已到期节点，wake 返回值只计普通通知。普通通知先到则允许重检一次，
仍为假时沿用原截止时间。超时或取消摘链后不再执行条件，后续等待不继承取消。
调度、有效唤醒和取消都会裁决到期。存在有限 AP 等待时 PIT 也检查到期。
pending 只作快照，返回时间受调度延迟影响。

共享条件的写入使用原子操作或明确同步，写完才唤醒。条件在等待锁下运行，
允许通知其他队列，禁止分配、睡眠或取得可能由唤醒者持有的锁。
线程入队后、切栈前即可通知或取消。此时快照可暂时显示 RUNNING，调度器会在安全切栈后
接收该通知。不得根据快照推断其他线程已停止访问上下文，回收以 join 或 reap 成功为准。

入口函数与 context 指向的内容必须保持有效直至线程结束。可抢占的工作线程
访问共享可变状态需要保护。单次[内存操作](../development/early-exceptions-and-memory.md)
内部已保护，多步事务和对象生命周期仍由调用方协调。不要依赖
yield 提供 SMP 内存屏障。

休眠和等待要求可调度的工作线程且 IF 开启。join 的调用方限 BSP 工作线程。join 独占目标直到回收。
无效 ID、启动线程、自身、进程线程、其他等待者已持有的目标和 join 环返回 INVALID。
超时或取消立即归还回收权，调用返回时旧目标可能已经被其他线程回收。进程线程
只由进程层回收。详见[实现与验收](../development/kernel-threads.md)。
