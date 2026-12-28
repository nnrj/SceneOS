# BSP 内核线程

M3 首阶段提供 BSP 上的协作式线程。启动上下文成为常驻线程，另有 8 个固定
工作槽位，所有线程共享当前内核页表。普通启动只初始化启动线程，不创建后台
任务，现有 framebuffer 场景和输入消费者行为不变。默认只在 yield、阻塞等待或
退出时切换。另提供显式启用的 PIT 工作线程抢占，普通启动保持协作模式。

## 调度与上下文

`core/thread.c` 管理 READY、RUNNING、BLOCKED、EXITED 状态。每轮按槽位递增顺序
选择符合条件的 READY 工作线程，轮末返回启动线程。yield 没有候选者时直接成功
返回。调度状态修改及切栈期间关闭本地中断；
恢复旧线程时恢复该次 yield 保存的 IF，新线程先恢复创建时的 IF，再调用入口。
创建、yield、退出及回收要求普通线程上下文且 IF 开启，拒绝从可屏蔽 IRQ 或已
关闭中断的临界区调度。这不是 SMP 锁，也不允许从 NMI/异常处理器调用。

架构边界由 `scene/arch.h` 的 continuation 接口提供。核心不解释保存区；x86-64
实现放在 `arch/x86_64/context.c/.asm`。切换位于 C 调用边界，保存 RSP、RBX、
RBP、R12–R15 与栈上的返回地址；调用者保存寄存器依照编译器的普通调用规则。
新栈经 RET 进入 C trampoline，入口满足 `RSP + 8` 的 16 字节对齐，依据
[x86-64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI/-/blob/master/x86-64-ABI/low-level-sys-info.tex)。
当前不切换 FPU/SIMD、TLS、CR3 或用户态状态，线程禁止使用浮点/SIMD。

## 工作线程优先级

协作让出、等待、退出和 PIT 时间片到期共用四轮循环。各轮依次允许全部线程、
仅高、普通及高、仅高。每个槽位每轮最多被选一次。持续就绪且等级固定时，低、
普通、高每周期分别运行 1、2、4 次。所有线程均为普通等级时保持原轮转顺序。
启动线程在每轮后有机会执行限量定时器分派。若下一轮没有候选者，直接跳过空轮，
只剩低优先级线程也能立即运行。idle 探测不消耗轮次，全部回收后从第一轮重启。

调级改变后续选取资格，不移动槽位，也不改变 FIFO 通知顺序。运行机会的保证
依赖线程持续让出或时间片能正常结束。协作模式中不让出的线程、长时间的不可抢占区
或阻塞的回调仍会拖慢其他线程。当前没有实时延迟或优先级继承保证。

## 不可抢占区

启动线程和工作线程各自维护 32 位嵌套深度。在普通上下文配对调用
`scene_thread_preempt_disable()` 和 `scene_thread_preempt_enable()`。仅修改计数
期间短暂关中断。深度非零时所有会切栈的普通调度入口都拒绝调用。它不能覆盖
中断共享数据或提供 SMP 互斥。保持区间简短，禁止未配平就返回工作线程入口。

## 可选 PIT 抢占

启动线程在没有其他线程记录时设置非零时间片，单位是 100 Hz PIT 已交付的 tick。
每次选中工作线程重新装入时间片。启动线程不参与倒计时，仍负责主动 idle/yield。
普通输入 IRQ 只标记就绪，Local APIC timer 向量 48 不计入时间片。

架构层先完成 IRQ0 handler 和 EOI，只在从 IF 开启的 Ring 0 返回时调用调度钩子。
进入时中断仍关闭，汇编已保存通用寄存器。时间片耗尽时复用原 continuation
切栈，被打断线程的 IRQ 帧留在自己的保护栈上。下次选中后从同一调用点恢复，
经汇编恢复通用寄存器并 `iretq` 返回。中断处理期间不调用定时器回调或等待条件。
若处于不可抢占区，剩余 tick 停在 0，最外层退出时合并为一次轮转。

可抢占代码必须保护共享可变对象。线程状态变更和软件定时器堆操作已用本地
中断保护。物理分配、页表和内核堆已对单次调用提供[不可抢占保护](early-exceptions-and-memory.md)，
调用方仍需协调多步操作与资源生命期。普通启动暂不自动开启抢占，仍限单 BSP、Ring 0 和整数现场。

## 栈与生命周期

线程栈虚拟区为 `[0xffffc10000000000, 0xffffc10000050000)`。每个槽位保留 40 KiB：
前后各一页不映射的保护页，中间 32 KiB 为按需分配、清零、可写且 NX 的内核栈。
本阶段按约定独占该范围，正式虚拟地址保留区管理尚未实现；其他模块不得映射它。
启动线程继续使用既有栈，不拥有这类栈页。

创建只在全部栈页映射和初始 continuation 完成后发布 ID；失败会撤销本次已完成
的栈页映射并归还物理页，输出 ID 保持原样。ID 从 1 开始单调分配，0 无效，
耗尽后拒绝创建，不循环重用旧 ID。槽位可以复用，旧 ID 不能命中新线程。

入口函数返回等价于显式退出。退出标为 EXITED 并切到其他 READY 线程，不能在
正在使用的栈上释放自己。其他线程调用 reap 才撤销栈映射、归还物理页和释放槽位；
已退出未回收的线程仍占容量。上下文参数由调用方持有，至少保持到入口结束。
启动线程不能退出或回收，因此总有一个可运行的返回上下文。

当前分页层仍保留空中间页表：首次使用栈区域可能消耗中间表页，后续反复创建/
回收应保持物理页数量不再减少。这与每次正确归还栈数据页并不冲突。没有自动
回收器、阻塞 join、sleep 或强制终止；这些属于后续调度工作。
输入队列仍只允许一个消费者，创建线程不意味着队列或堆已经成为 SMP 安全接口。

## 等待队列与输入唤醒

`scene_wait_queue` 必须零初始化，队列与条件上下文在所有等待者完成前保持有效，
不能复制或重置活动队列。工作线程通过 `scene_thread_wait(queue, condition,
context)` 等待；条件回调在 IF 关闭时运行，必须简短、不阻塞且不能开启中断。
检查条件和链接到队列在同一关中断区间内完成，因此不会在两者之间漏接设备 IRQ。
条件已满足时立即返回；否则转为 BLOCKED，保存 continuation 并让出 CPU。

`wake_one` 按等待队列 FIFO 解除一个等待，`wake_all` 解除当前所有等待；两者都
可由普通上下文或可屏蔽 IRQ 调用，保留 IF，只标记 READY，不在中断中切栈。
实际执行仍按调度器槽位轮转，不承诺批量唤醒后的执行顺序。醒来后重新检查条件，
若仍不满足就回到队尾；唤醒通知不代表资源一定可用。调用方先更新条件再唤醒，
若条件状态也会由 IRQ 修改，应使用相同的关中断保护。NMI 与 SMP 不在契约内。

启动线程禁止在队列中阻塞，由它驱动空闲循环，所有工作线程等待时仍有可运行上下文。
普通启动不创建后台消费者。
`scene_input_wait(event)` 是单一输入消费者可选择的阻塞接口：条件回调在关中断
时尝试 pop，已有事件立即取得；否则 IRQ1/IRQ12 成功入队后唤醒消费者。原有
非阻塞 pop、设备解码、原始事件结构和容量不变。文本转换在等待返回后由消费者
按需调用，不进入 IRQ。该接口不会自动提供多消费者扇出。

## 截止时间和取消

`scene_thread_wait_until` 使用绝对单调纳秒，`scene_input_wait_until` 复用相同
契约。条件可直接取走资源，首次尝试优先于检查截止时间。条件未满足才等待，
普通唤醒后按原截止时间重检。已超时或取消的等待者恢复时跳过条件，避免取走迟到
的输入。按 ID 取消只影响当前 BLOCKED 调用，调用方需协调同一线程的连续等待。

调度器在选择下一线程前、通知非空队列前及取消阻塞等待前，关中断扫描最多 8 个
工作槽位。遇到有限等待才采样一次时间，先摘除所有到期节点，再处理通知或取消。
摘链通过内嵌双向链接完成，同一节点只转为 READY 一次。不会分配软件定时器或
在 IRQ 中调用条件。查询不推进超时，已就绪线程必须再次被选中才能返回。

## 启动线程与空闲循环

普通启动结束后，启动线程循环执行 `scene_thread_idle_once()`，不占用工作槽位。
关中断后检查等待截止时间、READY 线程及软件定时器堆顶。有工作则跳过硬件等待，
无工作则由架构层执行相邻的 `sti` 和 `hlt`，返回时 IF 开启。依照
[Intel STI 指令说明](https://intel.github.io/SDM/instruction/STI.html)，从 IF 关闭
开始，下一条指令执行前不会响应可屏蔽中断。这样可避免检查后、休眠前漏掉唤醒。
NMI 不在该保证内。异常和 panic 仍永久停机。

每轮在普通上下文最多执行 32 个到期回调，然后 yield 一次，重新检查等待截止时间。
无工作时依赖 100 Hz PIT 或设备 IRQ 唤醒。这里没有按截止时间编程硬件，回调或
线程延迟可能超过一个 tick。启动后首次从等待返回且 PIT 已前进时，串口仅报告
一次 `BSP idle interrupt wakeup: verified`。这不提供可见交互。

## 验证

```powershell
python tools/scenectl.py smoke --threads --timeout 15
python tools/scenectl.py smoke --threads --pic --timeout 15
python tools/scenectl.py smoke --threads --tsc-clock --timeout 15
python tools/scenectl.py smoke --preset release --threads --timeout 15
python tools/scenectl.py smoke --thread-guard --timeout 15
python tools/scenectl.py smoke --preset release --thread-guard --timeout 15
python tools/scenectl.py smoke --thread-wait --timeout 15
python tools/scenectl.py smoke --thread-wait --pic --timeout 15
python tools/scenectl.py smoke --preset release --thread-wait --timeout 15
python tools/scenectl.py smoke --preset release --thread-wait --pic --tsc-clock --timeout 15
python tools/scenectl.py smoke --thread-idle --timeout 15
python tools/scenectl.py smoke --preset release --thread-idle --pic --tsc-clock --timeout 15
python tools/scenectl.py smoke --thread-preempt --timeout 15
python tools/scenectl.py smoke --preset release --thread-preempt --pic --tsc-clock --timeout 15
```

线程自测分三轮运行，每轮填满 8 个工作槽位。它检查固定轮转顺序、每线程不同
的寄存器与栈哨兵、ABI 对齐、运行中 PIT 前进、IF 关闭时拒绝调度、容量耗尽、
显式/自动退出、未回收槽位、失效 ID 和复用后的清零。故意占用第四个栈页验证
前三页分配的失败回滚；回收后验证所有数据页不再映射，后两轮物理空闲页数量
与首轮预热后的基准相同。汇编验收位于架构目录，仅在专项构建中启用。

`--thread-guard` 在真实工作线程中写入下保护页，要求向量 14、CR2 为
`0xffffc10000000000`，且原因是 supervisor 对 non-present 页的写入。该用例
不会出现 `Bootstrap complete`，不能等同于所有栈溢出或双重故障路径都已验证。
普通 smoke 会拒绝意外异常。各专项选项互斥，普通构建均关闭。

`--thread-wait` 先验证 FIFO、伪唤醒重检、预先满足条件、wake-all、IF 保持、无效
队列和禁止阻塞启动线程。截止时间专项覆盖零时限、多个同时过期、过期队首让出
通知、伪唤醒后保持时限、取消头中尾、过期与取消竞争、失效 ID 及取消后迟到输入。
随后运行真实输入消费者。先放入一个合成事件验证已有
数据的立即取得，再由启动线程确认消费者 BLOCKED 后才输出 Monitor 注入标记。
键盘按下/释放、鼠标移动、滚轮和按钮共五组硬件注入，最终加上缓冲事件共消费
7 个有序事件且零丢失。启动线程在注入间使用空闲循环，交付必须经输入 IRQ。

`--thread-idle` 验证拒绝工作线程、关中断及回调递归进入，READY 线程/到期回调
跳过硬件等待，PIT 前进、超时、回调通知和自重排回调的单轮上限。普通非故障
测试同样要求空闲中断唤醒标记。

`--threads` 在启动线程和每轮第一个工作线程中验证两层保护、过度释放拒绝、
关中断操作拒绝、禁止调度和等待、条件无副作用及区内 PIT 前进。另在调级前后
各跑八轮，逐轮检查各级次数和启动线程定时器。还覆盖阻塞中调级、仅低优先级
就绪和无效调用。`--thread-wait` 验证不同等级不会改变 FIFO 唤醒次序。

`--thread-preempt` 以两个 PIT tick 为时间片，让两个不主动 yield 的汇编循环
互等 12 轮。校验通用寄存器、栈、进位标志探针、线程身份和切换统计。另测
高低优先级忙线程八轮内的逐轮抢占次数、嵌套区跨多次 tick 后最外层退出、
忙线程下的超时及软件定时器、PS/2 按下和释放。
仅在接收者阻塞且忙线程已被抢占后才注入按键。停止并重启时验证计数重置，
改用一个 tick 时间片测试双线程内存读写，最后回到协作模式。
保护页、异常和缺页专项仍独立运行。

后续审计共享资源保护，推进线程容量与用户态。Ring 3 还需用户态返回
现场、TSS RSP0 切换、地址空间和系统调用。
