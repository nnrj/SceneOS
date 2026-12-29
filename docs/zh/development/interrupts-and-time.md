# 硬件中断与早期时间基准

## 启动顺序

异常 IDT 安装完成后，架构层先把 8259A 重映射到向量 32–47，并屏蔽全部 IRQ。
内存模块接管 CR3 后，中断层校验 Limine 提供的 ACPI RSDP，遍历 XSDT/RSDT，
校验 MADT checksum，并读取 Local APIC 地址、IOAPIC 地址和 Interrupt Source
Override。MMIO 页面映射到 SceneOS 专用高半地址，不向核心代码暴露物理寄存器。

Local APIC 启用时，初始化代码屏蔽其本地向量项和全部 IOAPIC redirection
entry，设置 spurious vector，再只开放 PIT 所在 GSI。Q35 的典型 MADT 把
ISA IRQ0 覆盖为 GSI 2；实现使用表内数据，不硬编码这个覆盖关系。若 RSDP 或
MADT 不可用，则保留 8259A 兼容路径。该回退在启用设备 IRQ 前，通过
IA32_APIC_BASE 全局关闭固件可能遗留的 Local APIC，避免其屏蔽的 LINT0 阻断
8259A 交付；`smoke --pic` 可强制验证这一路径。这是单 BSP 启动选择，不提供
运行时控制器切换。硬件依据见 [Intel SDM Vol. 3A §12.4.3](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf)。

## 固件拓扑与路由

依据 [ACPI 6.6 §5.2.12](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html#multiple-apic-description-table-madt)
按实际长度解码类型 0、1、2、5、9，跳过长度有效的未知项。最多接受 256 条处理器记录和
16 个 IOAPIC。APIC ID 和 ACPI UID 各自唯一。记录离线插槽，启动仅采用启用的处理器。
本地地址允许一次 64 位覆盖，并须与 IA32_APIC_BASE 相符。启动前按 CPUID 核实 BSP，
各核再检查本地 ID。支持解析 x2APIC 记录，工作模式仍为 xAPIC。

每个 IOAPIC 单独映射为不可缓存设备页，读取版本寄存器得到引脚数。IOREGSEL
为 8 位，重定向表从 0x10 开始，每项两个寄存器，因此接受 1 到 120 个引脚。
检查全部 GSI 区间无交集、无回绕，允许空洞和乱序。根据覆盖项取得 GSI，
减去命中控制器的起始 GSI 才得到本地引脚。显式覆盖优先于隐式同号映射。
重复覆盖、保留的极性或触发编码、必需线路缺失均拒绝。启用前若检查失败，
撤销临时映射，沿用 PIC。HPET、ECAM 与 PCI BAR 都避开已占用控制器页。

`smoke --smp` 在实际 CPU 上交叉核对身份，并用构造表覆盖双控制器、空洞、
IRQ12 到 GSI 36、IRQ0 到 GSI 2、64 位本地地址和畸形记录。当前 Q35 实测为
单 IOAPIC，双控制器中断投递仍需在相应平台验收。

## 中断入口

NASM 为 legacy IRQ0–15 生成向量 32–47 的入口，另设向量 48 为本地定时器、
向量 255 为 APIC spurious vector。公共入口保存通用寄存器、按 SysV ABI 对齐 C 调用栈，调用
分派器后恢复现场并执行 `iretq`。IRQ0 更新 64 位 tick，再按当前控制器发送
Local APIC EOI 或 8259A EOI。启用[工作线程抢占](kernel-threads.md)后，
只有当前调度源已完成 EOI 的周期事件可以在 Ring 0 或 Ring 3 返回时扣减时间片。
输入 IRQ 只发布事件。向量 49 和 50 用于[处理器间通信](../api/cpu.md)。

核心层维护固定 16 项 legacy IRQ 注册表。驱动通过 `scene_irq_attach()` 注册
handler；只有架构路由成功后注册才生效。重复注册、越界 line 和不匹配的注销
会失败，`scene_irq_detach()` 在清除 handler 前重新屏蔽 IOAPIC/PIC 输入。

MADT 的全部 ISA Interrupt Source Override 会保存到每 line 的 GSI/flags，而非
只处理 IRQ0。PIT 现在使用同一注册接口附着 IRQ0；公共中断分派器查表调用，
随后按当前控制器发送 EOI。目前不支持共享 IRQ，注册与注销也只允许在串行启动
阶段使用；并发安全和动态向量分配仍待实现。

## PIT 与 watchdog

PIT channel 0 使用 mode 2 rate generator（控制字 `0x34`），配置为约 100 Hz。
启动自测打开中断并
等待三个 tick；等待循环同时使用 TSC 的 20 亿周期上限作为启动 watchdog，
避免错误路由导致 QEMU 永久等待。

ACPI 遍历已从 APIC 驱动抽成共享查询层：校验 RSDP、XSDT/RSDT 与每张目标表的
checksum，并限制固件声明的长度。Q35 默认找到 64 位、100 MHz HPET，映射其
MMIO 页面、复位并启用主计数器，以它作为首选单调时钟。

核心时钟等待 PIT tick 边界，再以八个 tick 的 TSC 差值测量频率。HPET 路径将
这份测量用于诊断；没有合格 HPET 时，将其用于 TSC 回退。诊断测量失败不影响
可用的 HPET；没有 HPET 且测量失败才会使初始化失败。
`python tools/scenectl.py smoke --tsc-clock` 会强制走回退路径。当前默认 QEMU
CPU 没有声明 invariant TSC，因此回退时钟不能保证跨 CPU、休眠、迁移或频率
状态变化时的精度。

架构层按 [Intel SDM 的 CPUID.15H 定义](https://cdrdv2-public.intel.com/868137/325462-089-sdm-vol-1-2abcd-3abcd-4.pdf)
读取 `ECX * EBX / EAX`。只在支持该 leaf、分母和分子非零、晶振频率已枚举时
返回频率；使用 64 位乘积，避免先整除比例损失精度。缺失数据时返回零，不按
CPU 型号猜晶振频率，也不把 CPUID.16H 的处理器基础频率当成 TSC 频率。

诊断保留声明频率、PIT 实测频率和 invariant 标志。比较接受 1 MHz–10 GHz 的
频率范围，以声明频率为基准，使用 50,000 ppm（5%）容差；在 ppm 显示值取整前
判断边界。状态区分 `unavailable`、`invalid frequency`、`unmeasured`、
`within tolerance` 和 `mismatch`。缺少 CPUID 频率不会阻止启动，异常声明或
超差仅产生警告，绝不会覆盖 HPET 优先级或 PIT 实测回退频率。单次短采样和
invariant 标志均不构成跨 CPU 同步、迁移安全或真机长期精度证明。

两种来源使用同一纳秒换算：把商与余数分开计算，避免
`elapsed * 1,000,000,000` 直接溢出。时钟原点是来源初始化完成时刻，不是开机
或 Unix epoch。更长窗口的时钟精度仍待验证。

## 跨核单调性

所有核共用 HPET 时无需校正。使用 TSC 回退时，AP 上线后、发布并行线程前，
BSP 发起 16 轮请求。按 [Intel 的 RDTSC 顺序约束](https://intel.github.io/SDM/instruction/RDTSC.html)
在指令前后放置 LFENCE。每轮由 BSP 先读时间、发布序号，AP 读本地计数器并回执，
BSP 收到后再次采样。每核选择往返最短的一轮。AP 样本落在 BSP 两次读数之间时
保留零偏移，否则取区间中点减去 AP 样本。计算仅校正读数，保持硬件计数器原值。

读 TSC 时短暂关闭本地中断，使 CPU 索引和样本对应。先应用本核有符号校正，
原点之前按零处理，换算溢出饱和到 UINT64_MAX。两种来源都用原子比较交换
维护全局纳秒下限。时钟回退时读数可能暂时持平。启动测量不能排除
[长期漂移与休眠影响](https://docs.kernel.org/virt/kvm/x86/timekeeping.html)。

`smoke --smp --cpus 8 --tsc-clock` 检查各核校正快照，按核交接时间戳 16 轮，
验证全程非递减且最终有进展。去掉 `--tsc-clock` 验证共享 HPET。
`--clock-check` 单测双向校正、短窗口选择、原点前读数、回退与饱和。

## 可选 BSP Local APIC timer

`scene/local_timer.h` 提供硬件中断事件计数器，独立于单调时钟和软件定时器队列。
默认启动不校准或启动它。`--lapic-scheduler` 是普通内核的可选调度路径。
`smoke --lapic-timer` 编入独立自测，完成后释放硬件。
固定向量 48 走公共保存/返回路径，分派器更新本地定时器状态并发送 Local APIC
EOI，不占用 legacy IRQ0–15 的注册项，也不在 IRQ 中调用任意回调。

当前采用 xAPIC 的 32 位倒计数器和固定 16 分频。校准先等待 PIT 边界，在
屏蔽定时器中断的情况下计数 2–16 个 PIT tick（自测使用 8 个）；可用时用 HPET
原始计数器测量实际经过时间，否则用 PIT tick 与频率。日志中的频率是分频后的
倒计数速率，不是总线或 CPU 频率。等待沿用有界 watchdog，计数器耗尽、未递减、
参考时间无效或算术溢出都会失败。

单次延迟向上取整到计数单位，周期频率取最近的非零装载值。启动时最后写 initial
count；停止时屏蔽 LVT 并将 initial count 清零，遵循
[Intel SDM Vol. 3A §12.5.4](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf)。
停止不能撤销已进入 IRR/ISR 的中断；停止态忽略这类事件但仍发送 EOI。重新启动
前检查 IRR、ISR 和 LVT delivery status，尚有旧事件时返回失败，调用方应在允许
中断清理后重试。活动中再次启动也失败，不隐式替换现有定时器。配置与快照读取
保存并恢复调用方的 IF 状态，不会无条件开中断。

### 调度与唤醒

BSP 可在启动抢占之前独占本地定时器。周期频率跟随 PIT 配置，向量 48 在
EOI 后扣减时间片。IRQ0 继续更新兼容计数并监视本地计数器，不重复计费。
在周期模式下超过 40 ms 没有进展且无待处理中断时，IRQ0 停止本地计数，
从本次中断起接管调度。PIC 路径和校准失败保留原有 PIT 调度。

空闲线程关中断检查工作队列时取等待者和软件定时器中最早的有限截止时间，
能用 32 位计数表示时编程为单次事件。外部设备或 PIT 提前唤醒时也会恢复
周期模式，重新检查单调时间。重装遇到旧中断则等待其 EOI 后重试。到期回调
只在普通上下文分派。没有关闭兼容 PIT，仍会有周期性唤醒。

`--lapic-timer` 临时屏蔽 IRQ0，验证本地时钟抢占忙线程、分别唤醒软件回调与
等待者，随后恢复 IRQ0，模拟本地计数器停止并检查 PIT 接管忙线程。按
[Intel SDM 第 3 卷](https://cdrdv2-public.intel.com/671200/325462-sdm-vol-1-2abcd-3abcd.pdf#page=3404)
记录 CPUID.06H:EAX 位 2 的 ARAT 声明。QEMU 的 HLT 与停计注入不能证明真机
深度 C 状态、变频或跨 CPU 精度，相关验证及 TSC-deadline 仍待完成。

## 软件定时器队列

启动期静态保留 32 项，满时从堆申请与现有容量等长的新段。每段同时存放稳定的
记录和独立的小顶堆指针数组。位置互换只需更新指针和反向索引。64 位 ID 的低 20 位
定位槽位，高 44 位是全队列递增序号，耗尽后拒绝新请求。按纳秒截止时间和 ID 排序，
插入、取消、弹出均只需对数级堆调整。线程等待的截止时间单独保存在工作槽位中。

BSP 关中断保护堆结构，分配在恢复 IF 后进行。重新进入临界区再检查容量和需求，
处理被抢占期间的扩容、取消或回收。只摘下连续的空尾段，开中断后释放。中断处理
程序不执行回调。单一普通上下文在临界区外运行回调。[空闲循环](kernel-threads.md)
检查堆顶，每轮最多分派 32 项。

`--thread-idle` 覆盖关中断的静态容量、真实映射冲突下的扩容回滚、回调内替换、
旧 ID 拒绝、1,025 项混合截止和同刻顺序、两线程抢占及堆、页表和物理页回收。

启动自测用同一单调起点设定 5 ms 和 10 ms 两个绝对截止时间，取消 7.5 ms 项。
`--clock-check` 在插入 10 ms 项后刻意等待三个 PIT tick 再插入较早项，
覆盖宿主机在两次插入间暂停虚拟机的情况。随后验证执行顺序、取消
语义与空队列。等待窗口由 PIT IRQ 提供，但到期判断只使用选定的单调时钟，
不会假定若干硬件 IRQ 等于精确的墙钟时长。

## 自动验证

```powershell
python tools/scenectl.py smoke
python tools/scenectl.py smoke --page-fault
python tools/scenectl.py smoke --clock-check --timeout 10
python tools/scenectl.py smoke --clock-check --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --timeout 10
python tools/scenectl.py smoke --lapic-timer --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --pic --timeout 10
```

默认测试必须看到 `Interrupt controller: Local APIC + IOAPIC`、PIT GSI、
IRQ 生命周期验证、单个已注册 handler、100 Hz 频率、至少三个硬件 tick、
`Clock source: HPET` 和定时器顺序/取消验证。
`smoke --tsc-clock` 要求 `Clock source: calibrated TSC`。页故障测试也检查这些
步骤已完成，确保异常路径和 IRQ/时间路径可以共存。

除早期异常自测外，各模式也要求输出 TSC 诊断字段。`--clock-check` 在独立的
测试编译单元中覆盖缺失 leaf、零字段、非整数比例、大整数乘积、容差两侧、
无测量及不支持的频率范围；只有通过才输出 `Clock diagnostic edge cases: verified`。
当前默认 QEMU CPU 不枚举可用 CPUID.15H 频率，真实诊断为 `unavailable`。
合成用例验证解析和分类逻辑，不代表已验证某款真机的 CPUID 频率。

本地定时器自测覆盖算术边界、未初始化/非法/重复请求、周期交付后停止、单次仅交付
一次及旧中断清理后重新启动；清理用例故意关闭 IF 等到中断 pending，再验证停止后
立即启动被拒绝、恢复 IF 后旧事件不计数且可以重新启动。它还检查 PIT 继续前进、
IRQ 注册数不变。`--tsc-clock` 禁用 HPET 路径，从而选择 PIT 校准；`--pic` 要求
本地定时器报告不可用且 PIT 可继续运行。`--pic --keyboard` / `--pic --mouse`
分别回归主 PIC 与级联从 PIC 的输入路由。smoke 遇到 `[PANIC]` 一律失败。

有 HPET 时，自测额外用它实测八个 PIT tick 的速率，要求落在配置频率的
75%–125% 内。此宽容差用于捕获倍频等明显错误，不是精度认证。旧控制字 `0x36`
实际为 mode 3；本机 QEMU 的 IOAPIC 路径曾出现约两倍 tick 交付，使 PIT 校准
频率约为 HPET 结果的一半，因此已改为预期的 mode 2 并保留该回归检查。
