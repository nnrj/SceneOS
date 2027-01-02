# SceneOS 会话交接

> 更新时间：2027-01-02
> 新工作区：`E:\WORKSPACE\AgentWork\OSWork`  
> SceneOS 仓库：`E:\WORKSPACE\AgentWork\OSWork\SceneOS`

## 持续目标

当前持续目标是以 `2946cd9` 为基线的[路线图 M5.5](docs/zh/project/roadmap.md)。
用户已清除旧的全路线图目标，要求暂停扩大自举范围。保留机内工具链和已有验收，
后续自举、内核与长期工作保留在路线图。优先解决桌面文字、分辨率、窗口、按钮、
快捷键和 Windows 用户常用的操作习惯，接续终端、控件、桌面工作流、视觉和应用。
按原架构推进，用普通启动键鼠操作和截图验证。分阶段更新 CI、双语项目、开发与
API 文档并本地提交，不推送，不修改 NNOS 或系统环境。主动接续，重大调整与用户讨论。

上次普通启动交互目标已通过 QEMU 端到端验收。运行 `.\run.ps1`，待启动画面
切换为山景桌面。终端输入 `echo hello | upper`，点击 Counter 的 `+ 1`。
复验用 `python tools/scenectl.py smoke --desktop`。下文早期条目中的静态画面、
串口输出与尚无终端均记录当时状态。后续工作仍按原路线图推进。

## 新会话首先执行

1. 确认当前目录确实是新路径，不要继续使用已失效的
   `E:\WORKSPACE\00ProjectSpace\OSWork`。
2. 在 `SceneOS` 中执行只读检查：

   ```powershell
   Get-Location
   git status --short
   git log -5 --oneline
   ```

3. 预期分支为 `master`，本次路线图续开发的基准提交为（最新 HEAD 以 Git 为准）：

   ```text
   7bf2113 feat: boot a user-space desktop with PS/2 input, terminal and counter
   ```

   用户已推送此前的迁移恢复、时钟诊断和 Git 忽略规则改动（`f094ef3`）。
   Local APIC timer 与 PIC/PIT 修复为 `7e3c674`，文本输入为 `777c1bd`，
   滚轮为 `5fa99c6`，协作线程为 `b45b86f`，等待/唤醒为 `9cb3458`。
   用户已授权完成验证后执行 `git add .` 和 `git commit`
   保存阶段性成果，不推送远端。提交与工作树状态以实际 Git 为准。

4. 先阅读本文以及：

   - `README.md`
   - `docs/zh/project/architecture.md`
   - `docs/zh/project/roadmap.md`
   - `docs/zh/development/build-and-run.md`
   - `docs/zh/development/interrupts-and-time.md`
   - `docs/zh/api/interrupt-and-time.md`
   - `docs/zh/development/input-and-ps2.md`
   - `docs/zh/api/input-events.md`
   - `docs/zh/development/kernel-threads.md`
   - `docs/zh/api/kernel-threads.md`
   - `docs/zh/development/user-programs.md`
   - `docs/zh/api/process.md`
   - `docs/zh/api/storage.md`
   - `docs/zh/api/desktop.md`

## 项目定位与已确定原则

- SceneOS 是从零实现的 x86-64 桌面操作系统；NNOS 仅作历史和行为参考，不能
  直接复制成新内核。
- 图形界面采用 Windows 风格和常见操作习惯；命令行采用 Unix/Linux 语义：
  区分大小写、路径分隔符为 `/`。
- GUI 与内核解耦，没有 GUI 时系统仍能运行；但 GUI 和命令行均是一等交互界面。
- 当前内核采用模块化单体架构，并通过清晰边界保留未来拆分服务/微内核组件的
  可能性。
- 初期只支持 x86-64；架构相关代码放在 `kernel/src/arch/x86_64`，核心接口避免
  泄漏不必要的 x86 细节，为以后 ARM64 留出边界。
- 语言为 C17 + NASM；构建采用 CMake Presets + Ninja，Clang/LLD 工具链。
- 启动使用固定版本 Limine；Windows 下 QEMU 可直接用 UEFI 虚拟 FAT 介质，
  不依赖 xorriso。发布 ISO 在 Linux/macOS 或 CI 中用 xorriso。
- 许可证为 MIT。
- AI 模块属于后期用户态系统服务/应用层，并通过结构化 JSON 操作协议、权限和
  审计与系统交互，不进入内核。
- 稳定版前允许 API 随实现同步修改；首个稳定版之后强调长期兼容。
- 动态依赖远期采用“应用私有版本优先、系统共享版本回退”的策略，避免依赖地狱。

## 当前实现状态

### M0：可复现启动骨架

已完成：

- C17/NASM freestanding x86-64 工程。
- CMake Presets、Ninja、Clang/LLD。
- 固定版本 Limine，Windows/Linux 一键 bootstrap/build/run 脚本。
- 串口日志、panic、Limine boot info、内存图摘要。
- 简单 framebuffer 启动画面；无 framebuffer 时可 headless 继续。
- QEMU UEFI 虚拟 FAT 冒烟测试和 GitHub Actions。

### M1：异常与内存（初版完成）

- 自有 GDT/TSS/IDT、异常入口和寄存器现场。
- Ring 0 栈、关键异常 IST、异常与缺页诊断自测。
- 每区域位图物理页分配、释放和复用。
- SceneOS 自有 CR3、四级页表 4 KiB 映射/取消映射、地址翻译。
- 高半内核堆，支持块拆分、相邻空闲块合并、释放和复用。

已补单 BSP 下单次物理分配、页表及堆操作的抢占保护。
已支持动态中间表回收、启动与运行期物理保留、连续页分配和整段释放。
已支持堆扩展失败回滚、尾页归还、进程与打开文件 slab 缓存以及多核并发分配。

### M2：时间、中断与输入（初版）

- 8259A 兼容启动，ACPI RSDP/XSDT/RSDT/MADT/HPET 查询。
- Local APIC + IOAPIC，MADT IRQ override 路由。
- 固定 16 项 legacy IRQ 注册表；PIT、键盘和鼠标均经统一注册接口。
- PIT 100 Hz tick 与 watchdog。
- 首选 64 位 HPET 单调时钟，PIT 校准 TSC 回退，纳秒换算。
- CPUID.15H 声明频率与 PIT 实测 TSC 频率交叉校验；记录 invariant 标志、
  5% 容差、偏差及缺失/异常状态。诊断不覆盖 HPET 优先级或实测回退频率。
- 可选 BSP Local APIC timer：HPET/PIT 校准、单次/周期触发、停止、待处理中断
  清理与重新启动。专用向量 48，不占 legacy IRQ 注册项。默认仍使用 PIT，
  `--lapic-scheduler` 可启用本地抢占与单次截止唤醒，停计后由 PIT 接管。
- 强制 PIC 回归入口；PIC 回退在设备 IRQ 启用前关闭固件遗留的 Local APIC，
  修复兼容路径下 PIT 中断无法送达的问题。
- 小顶堆定时器队列从 32 项按需倍增，支持取消和空尾段回收。空闲循环在普通
  上下文每轮最多分派 32 项，关中断时不分配或释放。
- 共享 i8042 控制器层。
- PS/2 Set 1 键盘支持左右修饰键、Pause、Print Screen、小键盘、三种锁定键及指示灯。
- PS/2 鼠标支持 IRQ12、Explorer ID 4、IntelliMouse ID 3 和 ID 0 三字节兼容。
  九位相对位移、五键状态和双轴滚动可到达桌面，向上、向右为正。
- 统一输入 FIFO 含序列号和丢失计数。64 项静态启动，启动线程按压力扩至最多
  4,096 项，空闲 100 个 PIT tick 后回收。IRQ 不申请或释放内存。
- 受权桌面用 INPUT_RAW 读取语义按键，F8 或任务栏按钮切换 US、INTL 和 DE。
  右 Alt、拉丁死键和组合状态在消费者侧处理，终端按标量编辑并经管道传输 UTF-8。

当前输入队列依赖单 BSP、可屏蔽中断 handler 不嵌套和 x86 有序内存模型，尚不
是 SMP 安全通用队列。最多八个内核订阅可独立过滤、等待和读取。绝对坐标设备
仍待接入。普通启动由桌面进程调用 INPUT_RAW，按焦点通过 IPC 分发到应用。F9 开关离线拼音，按音节
选字后整段提交。点阵与索引来自只读 /share，授权与来源见 THIRD_PARTY.md。

### M3：线程、进程与用户态（初版）

- BSP 协作式线程：1 个常驻启动上下文，初始 8 个工作槽位，内核堆按需每次
  增加 8 个，上限 32 个。回收连续空闲尾组，共享内核页表。
- 架构层软件 continuation：C 调用边界保存 callee-saved GPR、RSP 与返回地址，
  保持 SysV 栈对齐，调度临界区与切栈期间关闭中断。
- 每工作线程 32 KiB 清零/NX 栈，前后未映射保护页；固定栈区从
  `0xffffc10000000000` 起，共 1280 KiB 虚拟范围。
- READY/RUNNING/BLOCKED/EXITED、主动轮转、自然返回或显式退出、其他线程显式回收，
  容量限制、单调 ID 与旧 ID 拒绝；部分栈创建失败回滚及物理页归还。
- 零初始化等待队列、关中断条件检查/入队、FIFO 单个与批量唤醒、醒后条件重检；
  启动线程保持可运行。`scene_input_wait()` 支持单一工作线程阻塞消费输入，
  由 IRQ1/IRQ12 的成功入队标记 READY，不在输入 IRQ 中调度。
- 等待与阻塞输入支持绝对单调纳秒截止时间、按 ID 取消当前阻塞和四种结果。
- 启动线程在初始化后驱动空闲循环，IRQ 唤醒后限量处理定时器回调并让出 CPU。
- 逐线程不可抢占区支持嵌套，深度非零时拒绝调度，区内保留中断交付。
- 可选 PIT 抢占覆盖 Ring 0 和 Ring 3，嵌套保护区内时间片用完会推迟到最外层退出。
- TSS RSP0 按目标工作线程切换，回到启动线程时恢复独立的 Ring 0 入口栈。
- 私有地址空间有独占低半区，支持共享高半内核映射、跨页复制、调度切换与回收。
- 工作线程低、普通、高三级调度机会比为 1∶2∶4，默认普通。每轮返回启动线程，
  FIFO 通知顺序独立于调度等级。
- `--ring3` 仅在专项构建执行内置用户程序，验证硬件切栈、PIT 返回和页保护。
  普通启动在加载用户程序前显式启动两 tick 抢占。休眠和 join 与条件等待共用
  调度及取消路径。切换时保存 x87、MMX、SSE2 和 FS/GS，支持静态 TLS。多核调度待实现。
  启动时克隆的共享表保持常驻。
- `--process` 验证正式进程执行和系统调用。每进程一条线程和私有根，父方等待并回收。
- 普通启动从 CPIO newc 只读模块加载独立的 `/bin/init` 与 `/bin/echo`。
  init 回收 echo 后负责启动和等待桌面。系统调用走 `int 0x81`，消息带发送方 PID。

### M4 和 M5：存储、Shell 与桌面（初版）

- 传统 ATA PIO、VFS、只读启动文件、可选 FAT32 数据盘、路径、继承的描述符、
  阻塞管道及重定向。普通 QEMU 使用 `build/<preset>/data.raw`，清理前请备份。
  支持嵌套目录、删除、元数据查询和使用中对象保护。
- `/bin/desktop` 负责合成、焦点、指针与任务栏。终端进程使用管道连接
  `/bin/sh` 和命令行工具。计数器进程管理自己的状态。鼠标支持拖动、最小化、
  关闭与重新打开，Tab 切换焦点。输入 `exit` 后终端回收 Shell，桌面回收终端。

## 最近关键提交

```text
7bf2113 feat: boot a user-space desktop with PS/2 input, terminal and counter
a3995a5 feat: run a user shell with blocking pipelines, redirection and Unix tools
1c016b1 feat: mount persistent FAT32 data and share VFS descriptors across user processes
9190a4b feat: add synchronous block I/O and validate ATA PIO on isolated QEMU media
b1af09e fix: serialize BSP IRQ registration and input publication under preemption
45bf998 feat: boot static ELF64 programs from initramfs with user runtime and child wait
be0c805 feat: deliver bounded user IPC with sender grants and interruptible waits
653fd30 feat: run preemptible user processes and reap isolated syscall and fault exits
cb25c97 feat: isolate worker address spaces and validate cross-page user copies
82d51f5 feat: exercise x86-64 Ring 3 transitions and user page protections in QEMU
2b7e082 feat: switch x86-64 TSS entry stacks with BSP continuations
af31190 feat: grow BSP worker records on demand and reclaim empty tail groups
175765d feat: weight BSP worker dispatch while preserving bootstrap and FIFO progress
1092be8 feat: protect BSP memory operations across worker preemption
ff2dbfd fix: anchor bootstrap timer checks to one monotonic sample
dfb97c7 feat: add opt-in PIT preemption of BSP workers on interrupt return
4d8d6bb feat: enforce nested non-preemptible regions for BSP threads
117b73b feat: drive interruptible BSP idle and bounded timer dispatch after boot
6193d67 feat: add cancellable monotonic waits and timed input on the BSP
9cb3458 feat: add wait queues and IRQ-driven blocking input
b45b86f feat: add cooperative BSP threads with guarded kernel stacks
5fa99c6 feat: add IntelliMouse wheel negotiation and correct PS/2 motion
777c1bd feat: add US keyboard text translation and UTF-8
7e3c674 feat: add BSP local timer and harden PIT/PIC paths
f094ef3 update
c8a57cb update
22cae93 feat: add PS/2 mouse input pipeline
8c35044 feat: add PS/2 keyboard input pipeline
aabc6e6 feat: add generic legacy IRQ registry
c9bd1f6 feat: update
131342d feat: update
8b3038d init
```

## 已验证命令

在 `E:\WORKSPACE\AgentWork\OSWork\SceneOS` 中：

```powershell
python tools/scenectl.py doctor
python tools/scenectl.py build --preset dev
python tools/scenectl.py build --preset release
python tools/scenectl.py smoke --timeout 10
python tools/scenectl.py smoke --exception --timeout 8
python tools/scenectl.py smoke --page-fault --timeout 8
python tools/scenectl.py smoke --tsc-clock --timeout 8
python tools/scenectl.py smoke --keyboard --timeout 10
python tools/scenectl.py smoke --mouse --timeout 10
```

截至提交 `22cae93`，以上构建和 QEMU 测试均通过。键盘测试通过 QEMU Monitor
注入 `A`，鼠标测试注入相对移动，分别验证 IRQ1/IRQ12、解码器和统一事件队列。
该提交时的 `run.ps1` 尚未接入 GUI。当前行为见下方 M5 验收。

### 2026-10-29 新路径验证（后续已由用户提交）

- 原 Dev/Release 构建目录已保留到 `build/before-relocation-20261029/`。
  新的两份 CMake 缓存均指向 `E:/WORKSPACE/AgentWork/OSWork/SceneOS`。
- 增加 `configure/build --fresh`，通过 CMake 重建所选 preset 的缓存。
  已用备份中的原始旧路径缓存实测 Dev、Release 恢复；串口历史日志和 SDK
  标记文件均保持原样。以后迁移无需手动删除整个构建目录：

  ```powershell
  python tools/scenectl.py build --preset dev --fresh
  python tools/scenectl.py build --preset release --fresh
  ```

- 修改前的新路径基线：Dev/Release 构建及六项原有 QEMU 测试全部通过，日志在
  `build/verify/baseline-20261029/`。
- 时钟改动后：Dev/Release 构建、六项原有 QEMU 测试、Dev 的 HPET/TSC 两种
  时钟边界自测，以及 Release 的 HPET 边界自测全部通过，日志在
  `build/verify/clock-20261029/`。新增验收命令：

  ```powershell
  python tools/scenectl.py smoke --clock-check --timeout 10
  python tools/scenectl.py smoke --clock-check --tsc-clock --timeout 10
  python tools/scenectl.py smoke --preset release --clock-check --timeout 10
  ```

- 测试后 Dev/Release 均恢复普通构建配置，所有自测开关及强制 TSC 开关为 OFF。
- 当前默认 QEMU CPU 未枚举可用 CPUID.15H 频率，真实诊断是 `unavailable`。
  22 组人工输入用例覆盖解析、乘积与容差等边界；这不等同于真机频率验证。
- CI 配置和中英文项目/开发/API 文档已同步；远端 CI、ISO 和真机本次未运行。
- 当前执行沙箱内 Ninja 曾两次停滞，退出本次启动的构建进程后，在沙箱外运行
  项目本地构建和有时限的无界面 QEMU 测试成功。未修改系统环境或 NNOS。
- 当日代理未 commit/push；这些改动后来已由用户提交并推送。
  `--fresh` 的使用与影响见构建文档。

### 2026-10-31 Local APIC timer 开发

- 修改前默认 Dev smoke 通过；本轮日志归档在 `build/verify/lapic-20261031/`。
- 新增 `scene/local_timer.h`、核心状态/校准/计数换算、xAPIC 硬件适配与向量 48
  入口，以及独立的自测编译单元。寄存器操作仅在架构层；启动、停止和快照操作
  保存/恢复 IF。活动定时器不能隐式覆盖，旧 pending 中断清理前拒绝重新启动。
- 增加 `smoke --lapic-timer`、`--pic` 和 panic 检查，默认所有新增开关关闭。
  `--lapic-timer --tsc-clock` 使用 PIT 校准；`--lapic-timer --pic` 验证硬件不可用
  时继续使用 PIT。该接口当前不接入调度器或软件定时器队列，也不改变 GUI。
- 首轮 PIC 测试捕获到 PIT watchdog 超时；修复后通过。失败现场保存在
  `dev-pic-run.log` / `dev-pic-serial.log`，修复后日志使用 `dev-pic-fixed-*`，
  未覆盖失败证据。
- 比较 HPET/PIT 校准结果时发现原 PIT 控制字 `0x36` 实为 mode 3，IOAPIC 路径
  的 tick 交付约为配置值的两倍。本地定时器测得约 62.4 MHz（HPET）与
  31.7 MHz（PIT），修改前基线也有同类速率现象。改用原本意图的 mode 2
  `0x34`，并增加以 HPET 实测 PIT 频率的 75%–125% 验收，防止仅有中断就通过。
  修复后 Dev 实测 PIT 约 99–101 Hz，本地定时器两种校准约 62.4/63.0 MHz。
  临时恢复旧控制字的负向验证实测 201 Hz，自测按预期失败；脚本已恢复新代码，
  证据为 `old-pit-control-negative-*`。修改前日志保留；最终回归日志放在同目录
  的 `final/` 下。
- 最终 16 组 QEMU 验收全部通过，均在修改后的代码上构建：

  | 配置 | 验证路径 | 组数 |
  | --- | --- | --- |
  | Dev / Release | `--lapic-timer`，分别使用 HPET、`--tsc-clock`、`--pic` | 6 |
  | Dev | `--exception`、`--page-fault` | 2 |
  | Dev | `--clock-check`，分别使用 HPET、`--tsc-clock` | 2 |
  | Dev | `--keyboard`、`--mouse`，分别使用 APIC、`--pic` | 4 |
  | Dev / Release | 普通 `smoke` | 2 |

- 各次命令均使用 `--timeout 10`，逐项保存 `*-run.log` 与 `*-serial.log`。
  Release 的 HPET/PIT 本地定时器校准分别约为 62.45/62.52 MHz；有 HPET 的四个
  自测中 PIT 实测为 99–101 Hz。负向用例按预期失败，不计入上述成功的 16 组。
- 最后两次普通 smoke 完成 Dev/Release 构建恢复：8 个自测/强制模式开关全为 OFF，
  两个默认串口日志都包含 `Bootstrap complete`，未残留本地定时器自测入口。
- `git diff --check`、Python 语法与 smoke 参数组合/互斥检查、双语文档结构和
  仓库文档链接检查通过。NNOS 仍仅有前述两个历史产物改动。
- CI 与中英文项目/开发/API 文档已同步。
- 短采样只用于初期评估；长期精度、ARAT/深度省电、SMP、TSC-deadline 和
  调度/睡眠唤醒集成尚未验证或实现。远端 CI、ISO 与真机本轮未运行。
- 本阶段已本地提交为 `7e3c674`，未推送远端。

### 2026-10-31 键盘布局与文本输入

- 新增 `scene/text_input.h` 与 `core/text_input.c`。转换是消费者调用的纯函数，
  当前仅支持显式 US 布局；不修改 PS/2 驱动或原始输入队列结构。
- 字母使用 Shift/Caps 异或，数字与标点只受 Shift 影响，保留重复与来源序列。
  Ctrl/Alt、释放、编辑/导航动作不产生文本；无效参数不修改输出。UTF-8 编码
  支持合法 Unicode 标量，拒绝代理码点、越界值和短缓冲区，且不附加终止符。
- `smoke --text-input --timeout 15` 增加独立自测：字母/修饰键组合、符号与重复、
  错误参数、UTF-8 标量与容量边界；QEMU Monitor 按就绪标记注入 15 组按下/
  释放动作，要求文本 `aAAa!b Z`、八个文本事件、正确来源序列和零丢失。
- 输入注入改为完整串口行匹配，避免步骤 1/10 冲突；未就绪不发送，错误退出时
  清理本次 QEMU。新增 `SCENEOS_TEXT_INPUT_SELF_TEST` 默认 OFF，普通配置显式
  重置为 OFF。CI 已增加 APIC、PIC、TSC 与 Release 文本验收步骤。
- 本阶段日志放在 `build/verify/text-input-20261031/`。14 组 QEMU 验收全部通过：

  | 配置 | 验证路径 | 组数 |
  | --- | --- | --- |
  | Dev | `--text-input`，分别使用默认 HPET、`--pic`、`--tsc-clock` | 3 |
  | Release | `--text-input`，分别使用默认 APIC、`--pic` | 2 |
  | Dev | `--keyboard`、`--mouse`，分别使用 APIC、`--pic` | 4 |
  | Dev | `--page-fault`、`--clock-check --tsc-clock`、`--lapic-timer` | 3 |
  | Dev / Release | 普通 `smoke` | 2 |

- 文本用例使用 `--timeout 15`，其余用例为 10 秒；各次命令和串口输出分别保存
  为 `*-run.log` / `*-serial.log`。五个文本路径都完成 15 组按下/释放，产生相同
  的八字符结果且队列零丢失。重复标志与非 ASCII 标量的编码由合成边界用例覆盖。
- 单独强制未达到注入标记的超时失败，验证本次启动的 QEMU 被回收、stdin 关闭；
  使用现有镜像，不改变正常构建缓存，日志在 `negative-timeout/result.log`。
- 最后的 Dev/Release 普通 smoke 通过；两套缓存共各 9 个自测/强制开关均 OFF。
  Python 语法、文本模式参数组合/互斥、双语文档结构及内部链接、`git diff --check`
  检查通过。原始输入队列与 PS/2 驱动未改，NNOS 的历史产物保持原状态。
- 中英文项目/开发/API 文档同步；此阶段不包含 GUI 文本控件、中文输入法、
  UTF-8 解码、Unicode 规范化、真机或远端 CI 验证。
- 按用户授权在完成验证后本地提交本阶段成果；提交记录以 Git 为准，不 push。

### 2026-10-31 IntelliMouse 滚轮与位移修复

- 鼠标启动默认按 200/100/80 探测并查询实际 ID，0/3 分别选择三/四字节；未知
  ID 或通信失败停止初始化。协议层与端口操作分开，命令/数据轮询拒绝 IF 开启
  时调用。成功注册 IRQ12 后才开启流模式，失败时注销本次 handler。
- 修复旧 X/Y `(int8_t)` 转换丢失包头符号位的问题，覆盖 -256 到 255 的九位值；
  ID 3 的第四字节按完整有符号八位解析，输入事件滚轮正值向上。保留溢出包丢弃、
  部分包跨 IRQ、三键快照、无变化包过滤和固定容量队列。
- 新增 `smoke --mouse-wheel`、`--mouse-basic`，均支持 PIC/TSC/Release。自测涵盖
  协商每一步失败、ID 0 回退、未知 ID、X/Y 和滚轮全值域、按键状态转换与溢出包；
  实际 QEMU 依次注入移动、三键按下/释放和双向滚轮，要求 9 / 7 个事件且零丢失。
- 基线通过，最终 13 组 QEMU 回归全部通过，日志在
  `build/verify/mouse-wheel-20261031/final/`：

  | 配置 | 路径 | 组数 |
  | --- | --- | --- |
  | Dev | `--mouse-wheel`，分别使用 APIC、PIC、TSC | 3 |
  | Release | `--mouse-wheel`，分别使用 APIC、PIC | 2 |
  | Dev / Release | `--mouse-basic`（Dev 另加 PIC） | 3 |
  | Dev | `--text-input`，分别使用 APIC、PIC | 2 |
  | Dev | 原 `--mouse` | 1 |
  | Dev / Release | 普通 `smoke` | 2 |

- 最终用例均为 15 秒上限。首轮测试发现 HMP dz 的正值实际表示向上，已按 QEMU
  官方实现校正测试注入，驱动方向契约不变。初次失败证据为父目录 `dev-wheel-*`；
  `dev-wheel-diagnostic-run.log` 是诊断日志函数名误写导致的编译失败，其同名
  serial 文件是前一次运行副本，不作为独立运行证据。
- 临时恢复旧八位 X 解码的负向测试被边界用例按预期拒绝，证据为父目录
  `old-sign-negative-*`。脚本 finally 恢复正确源文件并重新执行普通 Dev smoke。
- CI 与中英文项目/开发/API 文档同步；Python 语法、参数互斥、文档结构与链接、
  `git diff --check` 通过。正常配置会关闭 11 个自测/强制模式开关。
- QEMU 四字节路径与跳过探测的三字节路径已验证；不支持滚轮的设备对探测返回
  ID 0 的场景由脚本化传输覆盖，不等于真机测试。Explorer ID 4、水平滚轮、
  热插拔和丢字节恢复仍待实现。未运行远端 CI、ISO 或真机。
- 本阶段已提交为 `5fa99c6`，未推送；随后直接进入 M3。

### 2026-10-31 BSP 协作式内核线程

- 新增 `scene/thread.h`、`core/thread.c`、架构 context C/NASM 与专项 C/NASM
  验收。正常启动注册启动上下文；未引入后台消费者或改变输入/GUI 行为。
- 新增 `smoke --threads`、`--thread-guard`，支持 PIC/TSC/Release；脚本普通
  模式会拒绝意外处理器异常，只有显式异常专项允许对应故障。
- 三轮各 8 个工作线程，共 24 个，验证轮转顺序、独立栈哨兵、每线程不同的
  RBX/RBP/R12–R15 哨兵与栈对齐、持续 PIT tick、关中断时拒绝调度、容量耗尽、
  自然/显式退出、退出未回收状态、旧 ID、双重回收拒绝、栈清零和数据页归还。
  占用第四个栈页强制前三页回滚，预热后空闲物理页数不再减少。
- 实际工作线程写下保护页，得到向量 14、CR2 `0xffffc10000000000`、错误码 2
  （supervisor write / non-present）；该场景不是完整栈溢出/双重故障验证。
- 14 组最终 QEMU 回归全部通过，日志在 `build/verify/threads-20261031/final/`：

  | 配置 | 路径 | 组数 |
  | --- | --- | --- |
  | Dev | `--threads`，分别使用 APIC、PIC、TSC | 3 |
  | Release | `--threads`，分别使用 APIC、PIC | 2 |
  | Dev / Release | `--thread-guard`（Dev 另加 PIC） | 3 |
  | Dev | `--mouse-wheel`、`--text-input`、`--lapic-timer`、`--page-fault` | 4 |
  | Dev / Release | 普通 `smoke` | 2 |

- 均为 15 秒上限；保护页专项是按预期出现异常后通过，其余正常路径到达
  `Bootstrap complete`。首次构建曾因测试数组清零产生未提供的 `memset` 失败，
  改为逐项初始化后通过；`dev-threads-initial-run.log` 记录编译失败，同名 serial
  是此前普通启动副本，不作为线程运行证据。
- 临时省略 R12 恢复后，寄存器用例按预期发现工作线程失败；脚本 finally 恢复
  原字节，随后线程与普通 Dev smoke 均重新通过，证据为父目录
  `missing-r12-negative-*`、`restore-*`。
- CI、中英文架构/路线图/开发/API 与目录索引同步。普通 Dev/Release 的
  13 个自测/强制模式开关已确认全 OFF。Python 语法、参数组合/互斥、双语文档
  结构与链接、`git diff --check` 通过。未运行远端 CI、ISO 或真机。
- 本阶段已提交为 `b45b86f`，未推送；随后直接推进等待/唤醒与输入线程。

### 2026-10-31 等待队列与 IRQ 输入唤醒

- 为线程增加 BLOCKED 状态与内嵌等待节点。`scene_thread_wait()` 只允许工作
  线程，在同一关中断区间检查条件、入队并切换；已满足条件直接返回。唤醒后
  重新检查条件，仍不满足则回到队尾，避免把通知误作资源可用。
- `wake_one` FIFO 解除一个等待，`wake_all` 解除全部当前等待；保留 IF，可在
  可屏蔽 IRQ 调用，只标记 READY，不从 IRQ 切栈。队列必须 `{0}` 初始化，
  条件回调简短且不得开启中断；队列与上下文要存活到所有等待调用完成。
- 输入增加阻塞消费者 API，原有队列格式、容量、非阻塞 pop 和文本转换不变。
  成功入队唤醒等待者，满队列或无效事件不发通知；仍要求单消费者。
- `smoke --thread-wait` 先验证 FIFO、伪唤醒重检、预先满足条件、批量唤醒、IF
  保持、无效队列和启动线程不可阻塞。随后消费预缓冲事件，并在消费者确实
  BLOCKED 后才发五组 QEMU 注入：A 按下/释放、移动、滚轮、左键按下/释放。
  共消费七个有序事件（一个合成 + 六个设备事件），零丢失；启动线程不手动唤醒。
- 15 组最终回归全部通过，均为 15 秒上限，日志位于
  `build/verify/thread-wait-20261031/final/`：

  | 配置 | 路径 | 组数 |
  | --- | --- | --- |
  | Dev | `--thread-wait`，分别使用 APIC、PIC、TSC | 3 |
  | Release | `--thread-wait`，分别使用 APIC、PIC | 2 |
  | Dev / Release | `--threads`（Dev 另加 PIC） | 3 |
  | Dev | `--thread-guard` | 1 |
  | Dev | `--text-input`，分别使用 APIC、PIC | 2 |
  | Dev | `--mouse-wheel`、`--mouse-basic --pic` | 2 |
  | Dev / Release | 普通 `smoke` | 2 |

- 临时移除输入生产端 wake 后，消费者按预期停在第一个硬件输入步骤并明确失败；
  脚本 finally 恢复原字节，等待专项与普通 Dev 启动重新通过。证据位于父目录
  `missing-wakeup-negative-*`、`restore-*`。
- CI 与双语项目/开发/API 同步，新增开关默认 OFF；普通 Dev/Release 配置的
  14 个自测/强制开关全部 OFF。Python 语法、参数组合/互斥、文档结构/链接和
  `git diff --check` 通过。澄清 PS/2 轮询只支持启动期，IF 检查并非运行期事务管理。
- 尚无等待超时、取消、独立 idle 线程、抢占、SMP 或用户态；普通启动不会自动
  提供终端或可见交互。远端 CI、ISO 与真机本轮未运行。

### 2026-12-28 等待截止时间和取消

- 用户要求按原路线继续，确有必要调整时再讨论。未引入内核桌面或提前改动 AI 服务。
- `scene_thread_wait_until` 和 `scene_input_wait_until` 使用单调绝对纳秒，
  `SCENE_WAIT_FOREVER` 兼容旧接口。每次选择线程、通知非空队列或取消阻塞前
  检查到期，最多 8 个工作槽位。超时、普通唤醒和取消使用同一关中断摘链路径。
  `scene_thread_cancel_wait(id)` 仅作用于当前 BLOCKED 调用，不终止线程。
- 已扩展 `--thread-wait`、CI、双语开发与 API 文档。9 组 QEMU 回归通过，见
  `build/verify/m3-20261228/deadlines/`。Dev 等待（默认/PIC/TSC）、线程和普通
  启动，Release 等待（默认/PIC+TSC）、保护页和普通启动。未运行远端 CI、ISO 或真机。

### 2026-12-28 启动线程空闲循环

- 永久停机仅保留给故障路径。启动线程关中断检查 READY 与到期项，无工作时
  通过架构层相邻 STI/HLT 等待中断。PIT 保持 100 Hz。每轮最多运行 32 个到期
  回调，再 yield。普通模式无后台线程，仍显示静态场景，无光标和输入消费者。
- 非故障 smoke 要求 `BSP idle interrupt wakeup: verified`。新增 `--thread-idle`
  验证上下文、工作已就绪、计时唤醒、递归拒绝与回调上限。等待输入专项改用 idle。
- 12 组本地 QEMU 回归通过，见 `build/verify/m3-20261228/idle/`。Dev 空闲
  （默认/PIC/TSC）、等待（默认/PIC）、线程与普通启动；Release 空闲
  （默认/PIC+TSC）、等待 TSC、保护页与普通启动。未运行远端 CI、ISO 或真机。

### 2026-12-28 不可抢占区

- `scene_thread_preempt_disable/enable/depth` 支持逐线程嵌套。深度非零拒绝
  yield、wait、idle，未配平就退出会 panic。区内仍能接收中断，不能替代 IRQ 保护。
- `--threads` 扩充启动线程和工作线程检查。12 组 QEMU 回归通过，见
  `build/verify/m3-20261228/regions/`。Dev 线程（默认/PIC/TSC）、等待、空闲、
  保护页和普通启动；Release 线程（默认/PIC+TSC）、等待、空闲和普通启动。

### 2026-12-28 可选 PIT 抢占

- 仅由启动线程在无工作记录且位于 idle 外时启停。PIT IRQ0 handler 完成并 EOI 后，
  只在原 IF 开启的 Ring 0 返回路径计入时间片。中断栈帧留在工作栈上，恢复后回
  原返回路径。启动线程保持协作式。嵌套保护区到期在最外层退出时合并为一次切换。
- 软件定时器堆操作保护原 IF，回调仍限普通上下文，panic 输出前关闭中断。
  对物理分配、页表、堆等模块的多步访问仍需调用方保护。无 FPU/SIMD、用户态或 SMP。
- 新增 `smoke --thread-preempt`。两条不主动 yield 的汇编循环互等 12 轮，校验
  整数现场、栈和切换计数。另验证延迟抢占、忙线程下的等待超时、软件定时器、
  键盘中断、停止与重启。CI、双语接口、架构、构建和验收文档已同步。
- 26 组本地 QEMU 回归全部通过，见 `build/verify/m3-20261228/preempt/`。抢占
  覆盖 Dev/Release × APIC/PIC × HPET/TSC 共 8 组。其余覆盖协作线程、等待、
  空闲、保护页、输入、时钟、异常、缺页和普通启动。每组上限 15 秒。
- 独立副本移除 IRQ0 调度钩子，第一轮互等无法推进，测试按预期失败；恢复后
  重新通过。父目录有 `no-switch-*` 和 `restored-*` 日志。Dev/Release 普通
  构建的 16 个自测/强制开关均已恢复 OFF。未运行远端 CI、ISO 或真机。

### 2026-12-28 启动定时器自测修复

- 抢占内存回归中，Release 普通模式在初始化线程前出现一次定时器顺序 panic，
  见 `build/verify/m3-20261228/memory/release-ordinary-serial.log`。分三次读钟
  调度相对延迟时，插入间停顿超过 5 ms 就可能颠倒两个未取消项目的实际截止时间。
- 改成同一单调起点加绝对偏移。保留顺序与取消断言，`--clock-check` 在两次
  插入间故意等待三个 PIT tick。独立副本中相同延迟下，旧写法复现 2→1 并 panic，
  新写法 1→2 正常唤醒。证据在 `build/verify/m3-20261228/` 下的
  `relative-timers-*` 和 `absolute-timers-*`。Dev/Release 六组时钟回归通过。

### 2026-12-28 单 BSP 内存操作保护

- 新增内部 `memory/guard.h`，只在需要时获取一层不可抢占保护。嵌套堆增长、
  内存映射、位图更新走同一外层保护。关中断的调度器路径和串行启动期不额外
  取得保护。单个接口返回后不延长对象生命期；多步事务仍由资源使用者协调。
- `--thread-preempt` 重启后使用一个 tick 时间片。两条不主动让出的线程各八轮，
  同时持有物理页、新页映射和跨页堆块，验证不重叠、哨兵、零页、重复映射拒绝、
  保护深度与释放后页数。堆保留页单独计入。共享页表，不代表用户态地址空间隔离。
- `build/verify/m3-20261228/memory/` 中八种抢占配置通过，普通 Release 自测
  暴露的定时器问题已由 `ff2dbfd` 修复。未运行远端 CI、ISO 或真机。
- 修复后 29 组 QEMU 均获通过。首次并行运行 21 组通过，8 组在 15 秒内未出现
  内核启动标记（空日志或 UEFI 输出），原记录在同级 `final/`。8 组用相同断言
  串行复测通过，主机时限 35 秒，见 `serial/`。没有改变默认或 CI 时限。
  覆盖 Dev/Release、APIC/PIC、HPET/TSC、线程、内存、输入、时钟、异常、
  保护页和普通启动。两种普通构建已恢复 16 个选项 OFF。Python 语法、91 对
  互斥参数、双语文件对应、文档链接和 Git 空白检查通过。

## 2026-12-28 工作线程优先级

- 普通创建默认 NORMAL。新增带等级创建和按 ID 调级，快照包含等级。协作、
  阻塞、退出与 PIT 抢占共用四轮选择。每周期至少一轮允许全部就绪线程，
  轮末回到启动线程，跳过空轮。仅约束调度机会，不承诺实际 CPU 时间比例。
- 默认 Dev 基线与修改后的 Dev `--threads` 均通过（15 秒）。另 10 组 QEMU
  测试通过，见 `build/verify/scheduling-20261228/priority/`。包含协作逐轮计数、
  运行及阻塞时调级、跨等级 FIFO、PIT 忙线程轮转、空闲、保护页和普通启动。
  Dev/Release、APIC/PIC、HPET/TSC 均有覆盖。并行本地测试沿用 35 秒主机时限，
  普通构建已恢复，未改默认或 CI 时限。

## 2026-12-28 动态工作线程容量

- 新增 `scene_thread_worker_capacity()`。工作线程分组记录不迁移，在栈和初始
  continuation 成功后才申请新组。创建时复查上下保护页，部分栈映射冲突或堆
  分配失败不发布记录，不消耗 ID。等待、调度及有效性检查只访问现有组。
- Dev `--threads` 通过（15 秒）。三轮共 96 个工作线程，逐组扩展，验证栈、
  寄存器、失败回退、退出回收和堆占用。17 个并发等待者验证缩容、重扩容与
  跨组 FIFO。PIT 忙线程在扩展组内运行，初始组留空。
- 另 12 组本地 QEMU 测试全部通过，见 `build/verify/scheduling-20261228/capacity/`。
  覆盖 Dev/Release、APIC/PIC、HPET/TSC、保护页、空闲、等待、抢占和普通启动。
  普通构建已恢复。未运行远端 CI 或真机。

## 2026-12-28 入口栈与 TSS

- x86-64 continuation 保存内核入口栈顶和独立的执行 RSP。架构层在 IF 关闭时
  先更新 TSS RSP0，再切栈。启动上下文选择原有入口栈，IST 保持不变。
- 20 组本地 QEMU 均通过，见 `build/verify/scheduling-20261228/final/`。检查
  线程初次执行、yield、阻塞恢复、抢占返回和启动线程恢复。包含异常、页故障、
  栈保护页和时钟回归。Dev/Release 普通启动均已恢复。隔离副本移除 RSP0
  更新后，首轮工作线程 0 按预期失败；还原后通过，见同级 `no-rsp0-serial.log`
  和 `rsp0-restored-serial.log`。本阶段检查的是 TSS 值，尚未跨特权级运行。

## 2026-12-28 内置 Ring 3 程序与页保护

- 新增 `python tools/scenectl.py smoke --ring3 --timeout 15`。两轮各两个工作
  线程，在各自的用户栈运行固定代码。核对用户软件中断、PIT 返回、内核入口栈、
  用户寄存器和回收。临时 DPL 3 门仅在专项内启用。共享 CR3，无外部程序入口。
- 新增 `scene_paging_query_flags()`。拒绝未知标志、高半用户映射、用户叶项
  可写且可执行及放宽既有 supervisor 分支。报告四级合并后的权限。
  用户写代码、读 supervisor 页、读保护页、执行 NX 栈均需产生预期的向量 14、
  RIP、CR2、错误码。仅专项恢复这四类指定现场。详见 `docs/zh/development/ring3.md`。
- `build/verify/scheduling-20261228/user/` 24 组 QEMU 全部通过（本地时限 20 秒），
  含 Ring 3 的 Dev/Release × APIC/PIC × HPET/TSC 八种组合及线程、输入、
  异常和普通启动回归。同级 `ci/` 按 15 秒时限运行新增两条 CI 命令和两种
  普通启动，四组通过。隔离副本将首个预期错误码改错，收到 0x7 后按预期
  panic，还原后通过，见 `wrong-error-serial.log` 与 `error-restored-serial.log`。
- 普通 Dev 和 Release 各 17 个专项/强制开关 OFF，ELF 未包含测试符号。
  105 对互斥参数、Python 语法、双语文档和链接检查通过。未运行远端 CI、ISO 或真机。

## 2026-12-28 独立地址空间

- `scene/address_space.h` 提供私有根、私有页、查询和跨页读写。空间 ID 不复用。
  创建时共享高半区，新内核顶层分支向已有根同步。私有表支持部分分配失败回退、
  逐级空表释放与整棵低半区销毁。共享内核表仍保留。
- `scene_thread_create_in_space` 在发布前持有引用，回收时释放。切换时先选
  目标根，再更新入口栈并切栈。原有创建接口始终使用内核根。
- `--address-space` 使用 Ring 0 线程验证独立与共享根、同址不同页、跨页复制、
  失败回退、阻塞和 PIT 抢占。Dev 和 Release PIC/TSC 先按 15 秒时限通过。
  扩充共享引用验收后，`build/verify/process-20261228/space/` 20 组本地 QEMU
  回归均通过（时限 18 秒），两种普通构建已恢复。未运行远端 CI、ISO 或真机。

## 2026-12-28 进程生命周期与系统调用

- `scene/process.h` 提供同步映像加载、独立入口、64 KiB NX 保护栈、单调 PID 和
  一次性等待。用户进程要求先启动 PIT 抢占。系统调用走 `int 0x81`，共享编号在
  `include/scene/abi.h`。用户异常退出保留向量、错误码与地址。内核异常仍致命。
- `--process` 两轮核对同址忙循环抢占、进程身份、让出、时钟、非法调用、
  阻塞等待、六类用户异常和资源回收。测试映像为内置字节，尚未引入 ELF 和 initramfs。
- Dev/Release 共 18 组 QEMU 回归通过，含进程 6 组、Ring 3、抢占、地址空间、
  保护页、异常、等待、页故障和普通启动。普通构建已恢复，未运行远端 CI、ISO 或真机。

## 2026-12-28 进程间消息

- 系统调用 5 至 7 提供收发和接收方授权。每进程 8 项 FIFO，载荷 1 至 128 字节。
  发送先复制，阻塞期间按 PID 重查目标。接收先验证并写回完整结构再消费消息。
  父子之间可直接发送，其他发送者需显式授权。撤权和退出唤醒满队列上的发送者。
- `--ipc` 验证跨页复制与失败重试、身份、顺序、阻塞、超时、撤权、对端退出和回收。
  Dev/Release 共 12 组 QEMU 通过，含 IPC 6 组、进程、等待、抢占和两组普通启动。

## 2026-12-28 普通启动独立 ELF64 程序

- 用户程序与内核分开编译，介质包含 `/boot/initramfs.cpio`。Limine 按单模块加载。
  内核校验 newc 和静态 x86-64 ELF，按段映射、清零 BSS、构造对齐的 argc/argv 栈。
  `user/libc` 提供启动入口、内存与字符串操作、进程、消息和串口输出。
- 普通启动 `/bin/init` 调用 spawn、waitpid 执行 `/bin/echo` 并回收，
  启动线程再回收 init。运行 `python tools/scenectl.py smoke --timeout 15`
  后查看 `build/dev/serial.log`。目前屏幕静态，无交互 Shell 和用户态窗口服务。
- `--programs` 额外构建独立的 lifecycle，验证非法映像、父子 IPC、无效参数、
  等待重试、代码页错误、孤儿收养及回收。Dev/Release 共 24 组 QEMU 回归通过，
  含 6 组 programs 和原有调度、输入、内存及故障路径。已恢复两种普通构建。
  未执行远端 CI、ISO 或真机。

## 2026-12-28 单 BSP 共享资源抢占审计

- IRQ 注册、路由和分派在关中断区间完成，输入队列操作保护序列号、记录与索引。
  日志单次调用保持完整。线程开发文档列出内存、定时器、进程、IPC 等生命周期约束。
- `--thread-preempt` 加入持有 IRQ15 的忙线程与竞争者，验证排他、分派和 IF 恢复。
  Dev/Release 共 14 组 QEMU 通过，含抢占 4 组及输入、进程、IPC、用户程序、普通启动。

## 2026-12-28 M4 块设备和 ATA PIO 验证

- `scene/block.h` 提供有范围检查和 BSP 抢占保护的同步读写及刷新。x86-64 层
  识别传统主通道设备、核对序列号、执行 LBA28 轮询传输并限制等待时间。
- `--block` 仅挂接独立测试盘 `build/<preset>/block-test.raw`。核对容量与标记
  后由两个工作线程分别读写，宿主核对全部 4 MiB。Dev/Release 共 10 组 QEMU 通过，
  含块设备 6 组及用户程序、抢占和两组普通启动。未验证真机。

## 2026-12-28 VFS、文件描述符与 FAT32

- QEMU 普通 run 创建或复用 `build/<preset>/data.raw`，清理 build 前请备份。
  smoke 使用独立测试镜像。内核挂载只读 `/bin` 和可选的 `/data`，不格式化现有盘。
  每进程 16 个描述符，支持重复、继承、共享偏移、工作目录和相对路径。
  FAT32 限本项目生成的双 FAT 单扇区簇布局、8.3 短名、可扩展根目录。
- `--files` 通过两次启动同一张测试盘验证跨簇数据、截断、追加、目录增长、
  继承和错误出口。宿主另查两份 FAT、簇链和数据。Dev/Release 共 12 组 16 次启动
  通过，含 4 组双启动、进程、IPC、程序、块设备和两组普通启动。

## 2026-12-28 用户态 Shell、管道、重定向

- `/bin/sh` 接受 `-c` 或标准输入，支持引用、转义、八段管道、重定向、内建 cd、
  help 和 exit。工具有 echo、cat、ls、pwd、wc、upper。用户程序可通过 spawn_io
  在子进程中选择标准流。退出立即关闭描述符，等待方取得 EOF 或断管错误。
- `--shell` 覆盖输入命令流、8193 字节三段管道、文件重定向、异常命令清理。
  Dev/Release 12 组回归通过，含 4 组 Shell、2 组双次启动文件测试和普通启动。
  该阶段的普通启动尚未连接屏幕终端。

## 2026-12-28 M5 普通启动桌面与交互验收

- 从 init 启动受权的桌面 ELF。显示、矩形复制、输入、非阻塞等待与窗口父进程
  查询使用 ABI 23–27。合成、指针和命中测试均在用户态完成。窗口提交暂存，
  前台编辑只更新改动行。用户入口、调用约定和整数复制位于 `user/arch/x86_64`。
- `smoke --desktop` 仅在宿主侧驱动 QEMU，默认上限 60 秒，成功后立即结束。用 PS/2 键盘编辑、
  运行 `echo hello | upper`，写入 `/data/t.txt` 后再用 `cat` 和 `upper` 读回。
  截图核对 HELLO 字形、提示符、指针位置和背景恢复、计数器加一与清零。
  拖动、最小化、恢复、关闭和重开同时核对画面与串口回收记录。测试盘独立。
- 首轮 Dev/Release 回归 32 组、34 次启动，含四组桌面、两组双启动文件系统，
  覆盖进程、用户程序、IPC、抢占、等待、输入、内存、异常、计时和存储。
  日志保存在 `build/verify/process-20261228/gui/`。CI 已配置，未运行远端 CI、ISO 或真机。
- 将用户汇编集中到架构目录并扩展画面用例后，Dev/Release 复验 18 组、20 次
  启动均通过，日志位于 `build/verify/process-20261228/final/`。核对两种普通介质的
  内核和 11 个 ELF64 程序，24 个专项及强制选项全部为 OFF，未打包测试程序。
  两种构建的点击画面一致，见 `build/<preset>/desktop-clicked.png`。

## 2026-12-29 M1 动态中间页表回收

- 非叶入口记录运行时表的归属。移除叶项时逐级摘除空动态表，先同步高半区
  顶层入口到全部存活根，再执行本地失效，最后释放。保留有别名风险的克隆表。
  克隆失败和普通启动的物理页复用探针也归还全部临时页。
- `smoke --address-space` 直接核对所有私有根的顶层入口，验证各级分配失败、
  相邻及跨表映射、私有根上撤销和重建高半区映射。Ring 3 和线程栈从首轮
  开始核对表页及物理页收支。Dev/Release 16 组 QEMU 均通过，含桌面、
  抢占、异常和普通启动。日志在 `build/verify/memory-20261229/tables/`。

## 2026-12-29 M1 物理保留区与连续页

- 在写入分配表前合并启动保留区并选择元数据位置。每页四位区分保留、
  元数据、单页、块首、中间及块尾。运行时保留和释放先验证全段。
  单 BSP 的抢占回归现在跨切换持有连续页块。见[物理页 API](docs/zh/api/physical.md)。
- 加入 `smoke --physical`，验证哨兵、2 MiB 对齐、耗尽、部分释放拒绝、
  保留冲突回滚、碎片及恢复。15 组回归覆盖 Dev/Release、APIC/PIC、进程、
  抢占、桌面和普通启动。Release `--programs` 首轮限时 16 秒仅有固件输出，
  单独限时 25 秒复跑两次均通过。原始日志和复验记录分别在
  `build/verify/memory-20261229/physical/` 和同级 `physical-retry/`。

## 2026-12-29 M1 内核堆回滚与尾页归还

- [内核堆](docs/zh/api/heap.md)按对齐和实际大小计算缺口，先映射后提交。
  尾部空闲区由末块边界推导。回收整页后至少保留四页。释放只接受链表记录的
  起点，不解引用用户载荷伪造的前缀。空洞保持拆分、合并和复用。
- `smoke --heap` 覆盖跨表映射冲突回滚、跨页块头、无效释放、精确容量及尾页
  回收。线程、抢占、进程、IPC 和 ELF 树收紧到首轮页数平衡。Dev/Release
  18 组全部通过，包括普通启动、文件、命令行及桌面。日志在
  `build/verify/memory-20261229/heap/`。

## 2026-12-29 M1 slab 与内核使用者

- 每个缓存维护未满和已满链表，单页通过 HHDM 访问，物理状态单独标记。
  进程和普通打开文件按类型申请并清零，最后一个对象释放时归还物理页。
  管道仍是独立堆块。见[堆与对象 API](docs/zh/api/heap.md)。
- `--heap` 加入三页共 1050 个小对象、对齐、错缓存、满页重用与空页归还。
  `--physical` 覆盖无可用页，`--thread-preempt` 验证跨线程共享缓存，
  `--files` 和 `--shell` 验证 init 退出后缓存归零。Dev/Release 19 组
  回归均通过，含两种构建的键鼠桌面和普通启动。日志在
  `build/verify/memory-20261229/slab/`。

## 2026-12-29 M1 多核内存与同步任务

- `.\run.ps1 --cpus 4` 可运行四核普通桌面。Limine MP 适配、独立 GDT/TSS/IST
  和执行栈、xAPIC 唤醒与跨核 TLB 失效均进普通内核。内存票号锁覆盖堆、物理、
  slab 和内核映射，关中断等锁时主动处理失效请求。同步并行任务用于大矩形
  刷新。只在 BSP 运行用户态、调度和设备 IRQ，PIC 回退保持单核。最多 8 核。
- `smoke --smp` 交叉检查内容、关中断释放和反复换页。23 组 Dev/Release
  回归全部通过，含 2/4/8 核、PIC 回退、异常、进程、存储和两种四核桌面。
  日志在 `build/verify/memory-20261229/smp/`。详见[处理器 API](docs/zh/api/cpu.md)。
  此阶段完成 M1 并发内存，仍需 M6 的多核调度和负载均衡。

### 2026-12-29 M2 本地调度与唤醒

- BSP 支持运行时切换调度时钟源。空闲前比较等待与软件定时器的最早截止，
  唤醒后恢复周期计数。PIT 保留为看门狗，PIC 兼容路径自动保留 PIT。
- `--lapic-timer` 临时屏蔽 IRQ0 验证抢占、回调和超时，再在忙线程中停掉
  本地计数器，验证 PIT 能接管。记录 ARAT 能力，未验证真机深度 C 状态或变频。
- `build/verify/memory-20261229/dispatch/` 的 20 组 Dev/Release QEMU 测试通过，
  包括两种校准、强制 PIC、抢占、等待、进程和 IPC、单核与四核键鼠桌面。
  两种预设最后都回到默认配置并通过普通启动。

### 2026-12-29 M2 软件定时器容量

- 静态 32 项起步，满时按需分段倍增。指针堆和槽位反向索引支持按 ID 取消，
  序号耗尽后停止分配 ID。队列增长不改变空闲线程每轮最多 32 项的分派上限。
- `--thread-idle` 验证关中断余量、页冲突回滚、回调内替换、旧 ID、1,025 项
  顺序、两个生产者抢占以及堆、页表和物理页恢复。仅限 BSP 调用。
- `build/verify/memory-20261229/timers/` 的 16 组 Dev/Release QEMU 回归通过，
  包括四核、PIC、TSC、本地抢占、进程、Shell、键鼠桌面和最终默认启动。

### 2026-12-29 M2 动态输入容量

- BSP 输入 FIFO 有 64 个静态槽位，达到 75% 后由启动线程尝试倍增，上限 4,096。
  保留事件序号和等待者，普通上下文准备整批槽位后一次接入。扩容前仍可能溢出。
- `--thread-wait` 在真实输入消费者阻塞时扩容，确认七项交付零丢失。另验证部分
  分配回滚、混合 FIFO 顺序、满队列时一次预期丢弃、槽位复用和空闲回收。
- `build/verify/memory-20261229/inputs/` 的 18 组 Dev/Release QEMU 回归通过，
  覆盖等待、抢占、四核、PIC、TSC、键盘文本、鼠标两种包长、桌面与默认启动。

### 2026-12-29 M2 Explorer 鼠标与桌面路由

- 默认探测 ID 4，保留 ID 3、0 兼容。五键、水平/纵向滚轮经 IRQ12、INPUT 和
  WINDOW_POINTER 到达应用。保持输入事件 32 字节、窗口包 124 字节。
- `--mouse-explorer` 通过 QMP 注入 15 个有序事件，含按住侧键时双向水平滚动。
  `--desktop` 核对两侧键与滚轮实际改变计数器字形。仅在本地 QEMU 验证。
- 专项首次编译因测试数组窄化失败，显式限定字节后重跑。
  `build/verify/memory-20261229/explorer/` 的 16 组 Dev/Release 全部通过，
  包括三种协议、APIC/PIC、TSC、等待、抢占、单核和四核桌面、默认启动。

### 2026-12-29 M2 键盘布局、拉丁组合和 UTF-8 终端

- 普通桌面使用仅授权给桌面的 28 号 INPUT_RAW，保留 25 号 INPUT。F8 或任务栏
  切换 US、INTL、DE，支持 AltGr、死键和取消。终端按 Unicode 标量编辑和回显，
  管道、应用参数和窗口文本传输 UTF-8。包含拉丁字母和布局符号，尚无字素簇分段。
- `--text-input` 覆盖全部合法标量往返和非法前缀恢复，`--programs` 验证权限和
  两种接口写回失败重试。首次德语画面测试中 ü 的期望像素写错，读回字形后修正。
- `build/verify/memory-20261229/layouts/` 的 18 组 Dev/Release QEMU 全部通过。
  普通桌面检查布局按钮、重音字符编辑、跨进程管道回显和德语 zyü€ 字形，覆盖
  PIC/TSC、单核、双核和四核本地调度。两种预设均恢复普通启动。

### 2026-12-29 M2 拼音、候选与双格文本

- 终端输入 `echo `，按 F9，输入 `nihao` 后连按两次空格再回车，可回显“你好”。
  支持 Ctrl+空格、任务栏切换、分音、键鼠选字、翻页、撤销、取消和焦点隔离。
  当前按音节选字，无整词预测。BMP 外使用替代符，字素簇、复杂整形仍待推进。
- `python tools/text_assets.py --rebuild` 离线重建哈希一致。点阵覆盖 57,086 个
  BMP 字形，索引含 420 个拼写、26,702 个汉字，程序专项遍历全部 33,901 个候选关系。
  资源和两份许可随只读归档发布，不能执行或写入。CI 打包前校验哈希。
- 两组初测在尾段超过 60 秒。将预编辑更新缩至候选面板后，在原限时内通过。
  `build/verify/memory-20261229/pinyin/` 的 16 组 Dev/Release QEMU 通过。
  普通桌面含单核、四核、PIC/TSC、双核本地调度，逐像素验收选字和中文管道回显。
  另测文件持久化、Shell、程序权限、空闲、抢占、文本和 Explorer。未运行远端 CI 或真机。

### 2026-12-29 M2 输入订阅与等待

- 主 FIFO 之外提供内核私有的按键、指针或混合订阅。每个环形队列独立记丢失，
  共享同一次发布的序列号。主队列满不阻止订阅接收。订阅留在 BSP，桌面权限不变。
- 两个阻塞线程逐项核对 QEMU 实际键鼠事件。另测慢读者、关闭和重新订阅、旧 ID、
  超时、取消、满额回滚、内存归还与抢占。关中断发布，IRQ 不分配内存。
- 编译器生成的 memset 初次链接失败，改为内核与用户态共用整数内存操作，
  补重叠移动及对齐边界测试。`build/verify/memory-20261229/subscribers/` 中
  17 组 Dev/Release 全部通过，含 APIC、PIC、TSC、四核本地调度与普通桌面。

### 2026-12-29 M2 特殊键和运行期指示灯

- PS/2 Set 1 键盘协议与 IRQ 传输分离。Pause 合成释放，Print Screen 不改变
  真实 Shift。小键盘保留独立键位，编辑动作与布局映射留给消费者。
- 启动线程每轮至多写一个字节，IRQ1 收 ACK 和 RESEND。超时或重试耗尽后
  停止更新指示灯，按键仍可用。QEMU 检查设备应答，未验证真机灯光或热插拔。
- `build/verify/memory-20261229/keyboard/` 中 17 组 Dev/Release 回归通过。
  键盘专项通过 QMP 注入 12 步，覆盖 APIC、PIC、TSC。普通桌面核对 Num Lock
  两种状态、数字输入、导航插入和小键盘回车。三种鼠标协议、文本、等待、
  抢占、权限及普通启动均通过。

### 2026-12-29 M3 休眠、等待线程退出和回收权

- 工作线程按绝对单调时间休眠，支持取消。join 独占目标并回收，拒绝重复占用、
  自身、进程线程和等待环，超时或取消时立即放弃回收权。进程层独占其线程的回收。
- 用户态 29 号 SLEEP_UNTIL、运行库 `sleep_until` 和普通启动 `/bin/sleep` 已接入。
  在 Terminal 用 `sleep 0.5` 等待半秒。支持九位小数，输入错误和溢出返回 2。
- `build/verify/memory-20261229/join/` 的 23 组 Dev/Release 回归通过，
  含竞争、取消后提前复用、跨组回收、进程隔离、Shell 管道、等待与抢占、
  APIC/PIC、TSC、四核本地定时器、普通桌面和两种预设默认启动。

### 2026-12-29 M3 浮点、SIMD 与普通启动计算器

- BSP 每次切换都保存和恢复 512 字节的 FXSAVE64 现场。内核 C 仍只使用通用
  寄存器，用户 C 允许 SSE2，暂未启用 AVX。终端可运行 `calc (1.5+2)*3`。
- 本机 QEMU TCG 未交付 DIVSD 的 #XM 和非法 LDMXCSR 的 #GP，脚本按特定结果
  单独告警。用 `python tools/scenectl.py smoke --process --accel whpx --timeout 20`
  严格检查，两轮均收到这两种异常。KVM 路径留给具备设备权限的 Linux 环境。
- `build/verify/memory-20261229/fx/` 20 组和 `fx-app/` 4 组均通过。包含 WHPX
  的 Dev PIT 和 Release 本地计时器、寄存器隔离与回收、保护栈、IPC、文件、
  普通启动、键鼠桌面滚屏后计算结果、Shell 管道和错误输入。

### 2026-12-29 M3 静态线程局部存储

- x86-64 保存 FS/GS 选择子和隐藏基址。用户 ELF64 以 local-exec 访问 PT_TLS，
  复制模板后清零，运行库 `errno` 使用 C17 线程局部变量。仍保留负错误码返回。
- 首次含纯零 TLS 的 init 链接时可写段与只读段共页。已在链接脚本强制分开分页，
  保持加载权限检查。两轮验证 27 种错误 ELF 字段、八处映射失败回滚、保护页故障、
  无 TLS 模板、父子隔离、休眠和孤儿回收。进程专项独立验证不同 FS 基址与 GS 选择子。
- `build/verify/memory-20261229/tls/` 21 组 Dev/Release 通过。含 WHPX、
  PIT 和本地计时器、四核普通桌面、IPC、文件重启、Shell 和两种预设默认启动。
  M3 单 BSP 初版完成。每个进程仍限一条用户线程。动态 TLS 在下文的 M6 动态启动阶段接入。

### 2026-12-29 M4 FAT32 子目录和文件删除

- VFS 逐分量解析。30–33 号 MKDIR、UNLINK、RMDIR、STAT 已接入。终端可用
  `mkdir /data/work`、`ls -p /data`、`rm` 和 `rmdir`。按簇和目录项位置保护
  所有进程的工作目录和打开文件。先刷新删除标记再回收簇，尚无断电事务保证。
- `--files` 在独立盘上两次启动。宿主核对 22 个条目、11 个簇、文件内容、
  目录关系、两份 FAT、交叉和泄漏。`--block` 内存盘注入的 LBA 4 写错误为预期输出。
- 一次双核 Release 本地计时器回归在首个文件创建后失败。保留了
  `build/verify/memory-20261229/dir-damage/` 日志和盘，增加 ATA、块设备与程序诊断。
  `dir-repro/` 的 6 组复跑通过，首次原因未确认。`dir-slow/` 的写限速独立复现
  250 ms 误超时，现探测每阶段保留 250 ms，命令放宽至 2 秒。同步等待仍可能拖慢桌面。
- `directories/` 的 19 组 Dev/Release 全通过，含限速整盘核对、四组双启动文件测试、
  WHPX、IPC、Shell、双预设普通启动和键鼠桌面建目录、读写与删除。

### 2026-12-29 M4 文件复制、目录移动与异常恢复

- RENAME 34、PUBLISH 35、EXCL 32 和 PRIVATE 64。用户态 `cp` 先独占创建再发布，
  `mv` 支持移动目录树和改名，两者均拒绝覆盖。VFS 保护所有进程工作目录的祖先，
  拒绝循环移动。普通关闭或异常退出可能留有 `.TMP`，提交前不会占用目标名。
- 项目 64 MiB 数据卷在保留扇区 8–31 记录撤销日志。旧盘要求布局、备份和标识匹配、
  该区域全零，首次写入初始化。写前备份旧盘，勿用旧内核操作有待恢复事务的数据盘。
  详情见[存储接口](docs/zh/api/storage.md)。假定刷新顺序有效，真机掉电未验。
- `--block` 内存设备在移动、增长、删除、截断和建目录的 66 个写入或刷新点断开，
  核对重挂后的全部数据与 FAT。另查日志损坏、重放中断和瞬时失败，预期出现块错误记录。
  `--files` 首次盘面核验后只向隔离盘注入部分写入，第二次启动须恢复四个扇区和
  14 个脱链簇，再核对目录、内容和两份 FAT。
- `build/verify/memory-20261229/moves/` 的 20 组回归通过。含四组双启动、
  限速、WHPX、IPC、Shell、Dev 与四核 Release 桌面键鼠及常规启动。已恢复普通构建。

### 2026-12-29 M4 VFAT 长名与 Unicode 路径

- 长名最多 255 个 UTF-16 单元，目录项可跨三个不连续簇。显示名与短别名共同查重，
  采用 Unicode 16.0 简单大小写折叠，保留原始拼写，不规范化。转换表来源与离线复核见
  [第三方说明](THIRD_PARTY.md)。旧式短名仍以大写枚举。
- LIST_EX 36 以容量保护完整 UTF-8 名称。LIST 16 保留 128 字节上限，必要时用别名。
  路径和单个启动参数各含终止符 1024 字节，路径最多 128 层，Shell 和终端接受 4095 字节行。
  终端按 F9、输入 `nihao`、空格两次、F9 即可在路径中输入 `你好`。
- `build/verify/memory-20261229/unicode/` 的 20 组 Dev/Release 回归通过。四组双启动
  独立解码 29 项、核实 18 簇和两份 FAT。内存盘覆盖 82 个中断点、三簇逆序复用和
  畸形长名拒绝。含完整参数、WHPX、Shell、双预设普通启动与桌面键鼠输入中文路径保存和读回。
  桌面回归默认限时增至 75 秒，验收仍检查原始像素。

### 2026-12-29 M4 串口救援控制台

- `.\run.ps1 --console` 或缺少受支持的帧缓冲时跳过 PS/2，COM1 IRQ4 唤醒标准输入，
  init 直接管理 `/bin/sh`。使用同一套 ELF、管道与数据盘。空行 Ctrl+D 或 exit 重开，
  Ctrl+A 再按 X 退出 QEMU。Windows QEMU stdio 对粘贴和多字节输入有限制。
- 8192 字节接收环和 4095 字节编辑行，收包丢失、无效 UTF-8 和超长输入均丢弃整行。
  暂不支持终端信号或按字形宽度擦除。没有可用串口时保留空闲调度。
- `build/verify/memory-20261229/console/` 的 20 组回归通过。八组串口用例含无 VGA
  和 i8042、PIC/TSC、多核本地定时器、中文目录与溢出恢复。QEMU 的 Windows
  stdio 管道曾丢字符和 CR，自动回归改用本机 TCP 串口。另用独立临时盘验证交互启动参数、
  手动节奏的管道命令和退出快捷键。两组桌面像素和双预设普通启动均通过。

### 2026-12-29 M5 窗口与屏幕按需分配

- MAP_ANON 37 和 UNMAP 38 复用现有页表与回收路径，用户态 `scene_map` 与
  `scene_unmap` 申请及归还 RW/NX 清零区。每进程至多 32 段、每段最多 16 MiB、
  合计 32 MiB，每端留一个保护页。保留旧 ELF 映射和原加载上限。
- 桌面按实际分辨率分配合成和背景缓冲。客户端像素与暂存缓冲在回收时归还。
  `--programs` 验证 6 个分配失败点、4 个已有映像冲突、实际用满额度和 32 槽、
  同址隔离、上下界、NX、释放后访问与异常及孤儿回收。
- `build/verify/memory-20261229/regions/` 的 18 组回归通过，含 TCG、WHPX、
  SMP、地址空间、堆、IPC、存储、串口、桌面像素和普通启动。

### 2026-12-29 M5 窗口注册、启动器和输入丢失处理

- Start 或 F1 可启动多个终端、计数器和计算器，Tab 或 Shift+Tab 循环，Alt+F4 关闭。
  普通启动仍打开终端与计数器。客户端向桌面申请尺寸，桌面按 PID 管理最多八个窗口，
  复用既有匿名页、邮箱和回收入口。图形计算器与命令行 calc 共用求值器。
- INPUT_RAW 的 SCENE_RAW_GAP 标记主队列丢失后的下一项。窗口待发队列为丢失通知与
  关闭各留一个位置。遇到 Input lost 按 Esc 恢复。终端丢弃断开的编辑并拒绝提交超限输入。
- `build/verify/memory-20261229/windows/` 的 20 组回归通过，含 WHPX、PIC、四核、
  本地调度、串口、输入队列、进程、双启动存储、双预设桌面和普通启动。
  `smoke --windows` 用普通构建验收多实例、计算器键鼠输入、八窗口上限和清空后重开终端。
  支持 PNG 的 QEMU 另存 `build/<preset>/desktop-windows.png`。

### 2026-12-29 M5 文件选择的版本检查

- FS_REVISION 39 读本次挂载的变更序号，FS_GUARDED 40 可在同一 VFS 保护区中比较
  序号并执行 OPEN、RENAME、CHDIR、MKDIR、UNLINK、RMDIR。旧选择失效返回 -11。
  同卷其他写入也会使列表失效。要求客户端提示并重新选择，不自动重试。
- `build/verify/memory-20261229/guard/` 的 14 组回归通过。三组 `--files` 各启动两次，
  子进程替换同名同大小文件，旧版本无法删除、移动或截断新文件。另验等长改写、占用、
  坏指针与无效操作。每轮宿主核对 29 项、18 个簇和两份 FAT。已恢复普通构建。

### 2026-12-29 M5 图形文件管理器

- Start → Files 启动 `/bin/browse`。真实 VFS 工作目录、键鼠导航、文本和十六进制预览、
  新建目录及空文件、改名、复制、移动、删除确认、取消与冲突保护。操作说明见
  [用户程序](docs/zh/development/user-programs.md)。目录复制、回收站和文本编辑器未实现。
- DIR_INDEX 41 跟随改名后重新排列的文件。SCENE_O_STABLE 128 持有只读引用时排斥写者。
  `--files` 验证别名、继承、长文件名分页与编辑容量。文件管理器与 cp 共用独占发布代码。
- `build/verify/memory-20261229/browser/` 的 18 组回归通过，含三组 `--file-manager`，
  核对实际字形、滚轮、跨页改名、中文编辑、终端竞争、取消大文件复制与客户端回收，
  宿主核对四项内容、20 个簇和两份 FAT。另含三组双启动文件测试、WHPX、多窗口、
  双预设键鼠桌面和常规启动。支持 PNG 时另存 `build/<preset>/desktop-files.png`。

### 2026-12-29 M5 会话文本剪贴板

- Ctrl+Shift+C 复制，Ctrl+V 粘贴。终端支持键盘选区，Files 复制完整路径，计算器与计数器
  分别检查表达式字符与数字。仅保留本次桌面会话的单行文本，最多 4095 个 UTF-8 字节。
  复制由桌面按焦点发起，核对 PID、令牌、时限与分片，粘贴预留全部队列容量。
- `build/verify/memory-20261229/clipboard/` 的 18 组回归通过，已恢复双预设普通启动。三组 `--clipboard` 核对实际按键、选区、
  四个应用互传、汉字跨 96 字节分片、源窗口退出后粘贴、长路径盘面及 wc 输出。
  `--programs` 另验满长、伪造回复、超时、溢出和非法文本。支持 PNG 时输出
  `build/<preset>/desktop-clipboard.png`。详见[窗口协议](docs/zh/api/desktop.md)。

### 2026-12-29 M5 拖放前的复制冲突保护

- Files 与 cp 对每一份副本在同一挂载版本取得稳定源和独占暂存文件。新增
  SCENE_O_TRACK_REVISION 256，暂存描述符只跟随自身成功写入，其他提交使后续写和
  发布失败。保留按句柄丢弃，整卷版本会保守拒绝无关写入。异常退出仍可能留下临时文件。
- `build/verify/memory-20261229/tracking/` 的 14 组中 13 组首次通过。三组 `--files`
  双启动核对复制末尾的同名目录替换、版本冲突、清理与重新复制。Release IPC 首次
  16 秒限时内只见固件输出，未见内核启动标记，原因未定。`tracking-retry/` 中 30 秒
  独立复测两次均通过。

### 2026-12-29 M5 文件拖放和文件剪贴板

- Files 行按住左键拖动，放到同窗口目录行、另一 Files 的目录行或列表空白处。
  确认页显示完整源和目标，可翻页。复制普通文件或移动可写文件及目录，禁止覆盖。
  Ctrl+Shift+C 与 Ctrl+V 也可调出确认页。终端接收拖放时插入带双引号的单个参数。
- `build/verify/memory-20261229/drag/` 的 17 组回归通过，已恢复双预设普通启动。
  三组 `--drag-drop` 通过键鼠和原始像素验收取消、非目标窗口、带空格的路径、过期与同名冲突、
  两实例移动、剪贴板复制和带内容目录移动。宿主验证六项、七簇和两份 FAT。
  `--programs` 另验最长路径跨消息、窗口遮挡、错误发送者、延迟回复、回收与队列压力。
  支持 PNG 时另存 `build/<preset>/desktop-drag.png`。

### 2026-12-29 M5 设置与逻辑 DPI

- F1、上、回车打开 Settings。日夜主题、100/125/150% 缩放、布局、拼音和指针速度
  共用版本化会话，F8/F9 也参与同步。Apply 试用，S 保存。应用重绘主题，显示、命中
  与局部刷新共用逻辑坐标。现阶段为单显示器手动缩放。
- 仅 Settings 前台进程可提交。首次以私有暂存无覆盖发布到 `/data/SCENE.CFG`，
  更新比对原记录并在同一卷版本用 RDWR + TRACK_REVISION 打开，单笔写入 32 字节。
  异常退出可能留下 SCENE.TMP。遇到外部修改拒绝覆盖。
- `build/verify/memory-20261229/settings/` 的 18 组通过，双预设恢复普通启动。
  三组 `--settings` 通过两次启动、半速点击、两级缩放、终端与 Files 主题、
  德语键位和配置冲突验证。宿主检查像素、配置字节、两份 FAT 和分配簇。
  `--programs` 检查设置授权、版本、校验和及边缘映射，`--files` 另验并发写入。

### 2026-12-29 M5 补充平面与码位输入

- 用缓存中的 GNU Unifont 16.0.04 重建 19572 个补充平面字形和格宽索引，
  `python tools/text_assets.py --rebuild` 通过。终端下划线移到字形最后一行下方。
  Terminal 或 Files 编辑框按 Ctrl+Shift+U，输入 1f680，点击预览或回车插入 🚀。
- `build/verify/memory-20261229/codepoints/` 有 15 组通过。临时批处理给新图形测试
  误用了 16 秒，三次超时。按项目默认 75 秒在 `codepoints-recheck/` 补跑。
  普通 Dev/Release、Release PIC/TSC、Dev 双核本地调度已验四个字形像素、
  点击提交、拒绝代理码位、切换焦点、选区复制、命令行读写和 Files 预览与改名。
  宿主核对 UTF-16 长名、UTF-8 文件内容和两份 FAT。CI 增加两组 `--codepoints`。

### 2026-12-29 M5 字素簇与规范化显示

- `tools/text_assets.py --rebuild` 使用固定版本 Unicode 16.0.0 UCD。用户态 C 在
  `--programs` 下通过全部 1093 组扩展字素边界及 19965 组 NFC 测试，另验表外错误、
  满行拼接和长簇。普通启动不含测试向量。终端与 Files 按字素簇编辑、分页和显示。
- 输入 e 后 Ctrl+Shift+U、301、Enter，屏幕显示 é，原始分解形式保留在命令行、剪贴板与磁盘。
  当前单簇绘制上限 23 个标量或 32 格，超出显示替代符。连接符组合图形仍逐图绘制。
- `build/verify/memory-20261229/clusters/` 下 20 组通过，双预设已恢复普通启动。
  三组 `--codepoints` 验证组合重音、韩文、连接符、焦点与文件名。宿主核验两项三簇和两份 FAT。

### M5 离线整词输入

- 保留原有单字和空格键。加入 AOSP PinyinIME 二到四字词共 48,068 条和 Apache 2.0 声明。
  词组按匹配长度、频率排序，支持显式分音和混合选字。6 到 8 或点击选词，
  Page Up/Down 独立翻页，退格撤销一整次选择。最后一次提交仍走原有文本协议。
- `--programs` 检查 38,592 种拼写和候选上限。`--phrases` 用键鼠输入“你好世界”，
  重定向到“操作系统”，在 Files 中预览再改名为“背景”。宿主核验原文与两份 FAT。
  像素检查前将指针移出候选区，避免指针覆盖被检查的点阵。
- `build/verify/memory-20261229/phrases/` 共 20 组通过，含双核、PIC/TSC、
  WHPX 用户程序、文件管理器、剪贴板与拖放。Dev 和 Release 都已恢复普通启动。

### M5 双向文字与上下文整形

- AR 键位追加在 DE 后。US 输入 `echo ` 后连按三次 F8，按 S、B、L 得到 سلام。
  设置可保存 AR。单个 Lam-Alef 键通过一条 INSERT 交付两个普通字母。
- `tools/direction_tables.py` 从固定的 UCD 16 数据生成方向、连接属性和离线用例。
  宿主机与 `--programs` 均用同一 C 代码通过 770241 项方向类型、91707 项字符测试至 L2。
  专项还覆盖 GLYPH（26）绘制请求裁剪与非法字段。普通镜像不带测试向量。
- 终端和 Files 按可见行、字素簇首码位排序，合成器绘制上下文字形。
  显式方向控制符保留名称框。实际字节、选区复制、按键编辑按逻辑顺序。
  当前固定格支持 76 个阿拉伯字母、透明标记、连接控制与四种 Lam-Alef。
  跨软换行的段落、其他复杂文字和高级字体定位仍有限制。
- `--bidi` 验收两段高亮的连续逻辑选区、复制、括号、希伯来文、阿拉伯语键入、
  命令、路径与改名，核对原文和两份 FAT。`build/verify/memory-20261229/bidi/`
  中 Dev、Release 及 PIC/TSC、双核、WHPX 等共 24 组回归。普通启动仍走桌面。

## M6 固件表与 PCI 启动枚举

- `84d2e02` 之后，按 [PCI 验收](docs/zh/development/pci.md) 核对 ACPI 范围、MCFG、
  UC 设备页、只读 ECAM 和 CF8/CFC。内核按页保存设备清单，启动失败不发布残缺结果。
- 普通桌面和串口可执行 `lspci`，42 号系统调用只返回 16 字节记录。两种配置路径、
  四核和双核并发读取均已运行。QMP 每组核对 34 个功能和 61 个 BAR，包含同槽桥、
  高于 4 GiB 的地址和桥后 xHCI。当前没有启用 USB。
- `build/verify/memory-20261229/pci2/` 记录 Dev 和 Release 共 25 组回归，含硬件加速程序、
  双次启动文件恢复、内存、时钟、串口、桌面、Files 和最后的普通启动。未运行远端 CI。

## M6 PCI 驱动资源与现代 virtio-blk

- `ccd77a9` 后接入 [PCI 资源管理](docs/zh/api/pci.md)、内存 BAR 尺寸与恢复、DMA 页及代号、
  MSI-X 表项 0 和独立向量。已验证驱动重复申请与注销、部分重叠映射拒绝和过期 DMA 记录拒绝。
- `.\run.ps1 --virtio-disk` 让同一项目数据盘走现代 virtio-blk，缺省仍走 ATA。
  只选目标序列号与卷格式，不在物理盘执行验收。目录启动使用固件变量的临时快照。
  首次测试曾出现 OVMF 在数据盘写入 NvVars，隔离后按原断言通过两次启动恢复。
- `build/verify/memory-20261229/virtio6/` 和 `virtio7/` 共 27 组 Dev/Release 通过。
  QEMU 实测只读盘 EIO、同盘继续读、两线程写回和刷新、错误盘解绑、限速、PIC 轮询和 MSI-X。
  FAT32 日志中断后重启恢复、Files、中文桌面、设置和默认 ATA 启动均通过。
  仍限 Q35 直通物理地址、单队列和单个已绑定块设备。远端 CI 与真机未运行。

## M6 ACPI 处理器与中断拓扑

- MADT 解码处理器、离线插槽、地址覆盖和多个 IOAPIC，按版本寄存器推导 GSI 区间。
  对照 Limine MP、CPUID、APIC ID 和固件 UID。保留 PIC 回退和 IRQ2 级联。
- `smoke --smp --cpus 2 --cpu-slots 8 --lapic-scheduler` 及 4/6、8/8、2/2 在线组合通过。
  双控制器目前验证合成表、冲突、空洞和引脚选择。实际 Q35 为单控制器，仍需双控制器投递验收。
- acpi4 的 18 组 Dev/Release 回归通过，含 PIC、WHPX 程序、virtio、计时、输入与桌面，
  两套构建最后恢复普通启动。x2APIC 工作模式、AML 和运行时热插拔尚待实现。

## M6 跨核单调时钟

- TSC 回退在各 AP 启动后采样 16 轮，按最短往返窗口校正偏差。HPET 共用原点，
  两种来源均以全局纳秒下限防止回退。保留长期漂移、睡眠与变频的真机验收。
- `--smp` 按核传递 16 轮时间戳，`--clock-check` 覆盖偏差、饱和和回退。
  sync1 与 sync2 共 16 组回归通过，含 8 核、PIC、WHPX、四核桌面和两套普通启动。

## M6 多核内核线程调度

- `scene_thread_create_parallel` 沿用 ID、保护栈和线程记录。AP 使用独立调度栈与本地
  定时抢占，从共享集合按优先级和亲和性领取工作。PIT 检查停走并请求重装。BSP 接收
  完成通知，支持 join、超时与回收。大矩形桌面刷新走工作线程分块，容量不足由 BSP 补做。
- `--smp` 覆盖辅助核抢占、嵌套延迟、同步作业、看门狗、未绑定任务分配、12 条线程逐核
  迁移、XMM 和栈、堆回收与分块容量。8 核时不能仅凭首次运行的 CPU 判断负载，
  必须观察全部核参与未绑定任务。等待测试按 BLOCKED 状态同步，允许等待者被提前抢占。
- sched4 的 10 组、sched5 的 21 组有效启动、sched6 的 6 组均通过。补齐工具参数后
  WHPX 双核 Dev、四核 Release 通过，已复测普通桌面、virtio、窗口、进程和两套普通启动。
  仍需跨核阻塞与唤醒、用户态迁移、安全共享文件和设备服务。KVM 与实机尚未验证。

## M6 跨核阻塞与唤醒

- BSP 与 AP 共用线程等待队列、休眠、取消和截止时间。只在等待锁下公开已链接记录，
  按等待锁、调度锁的顺序同步，切栈前释放。通知发生于入队后且未切栈时，AP 标记
  待唤醒，BSP 通过 IPI 接收，避免并发使用同一栈。进程和 join 的回收仍由 BSP 负责。
- `--smp` 已覆盖混合 FIFO、双向切栈前通知、远端取消、超时与休眠。waitap3 中一次
  8 核 Release 首次绑定检查失败。发现 TSS 栈顶查询可在读核号后迁移，已保护两步并
  细分断言。原日志无法证明唯一原因。waitap4 的 18 组通过，含 7 组 8 核、
  WHPX 调度和进程、Ring 3、等待、IPC、双核桌面及普通启动。保留持续压力测试。

## M6 用户进程迁移和亲和性

- 每核独立切换 CR3、TSS 和保护栈。用户态时间片到期可迁入 AP，未退出旧栈与根前
  不发布线程。CPU 和时钟查询在原核返回。其余服务和用户异常携完整现场回 BSP，
  页故障先在原核取 CR2。所有撤销映射都等待在线核失效确认。进程仍限单线程。
- ABI 43、44 提供 CPU 取样和亲和性。进程复制父掩码，首次用户指令也遵守绑定。
  `--cpus 4` 桌面或串口可执行 `cpu`、`cpu 1 cpu`、`cpu 1 calc 1+2 | cat`。
- usmp3 的 6 组进程测试、usmp4 的 6 组 Shell、串口和 ELF、usmp5 的 12 组
  回归通过，含 8 核、WHPX 双核和四核、PIC、TSC、LAPIC、IPC、桌面、virtio
  文件管理器及两套普通启动。KVM 与实机未验证。共享服务并发仍待接续。

## M6 共享邮箱与进程登记

- 进程表增删、父子身份、授权、邮箱和通知使用同一等待条件锁。锁内不分配、
  不复制用户数据、不做 I/O。等待只保存 PID 和内核副本。AP 仅可向当前进程的
  已固定根复制输出。身份、让出、睡眠、IPC、只读 PCI 查询可在执行核处理。
- mipc1 一次八核断言失败，日志粒度不足。绑定之前也可能被定时迁移，已将交接计数
  窗口收紧到双方确认绑定之后，增加分段诊断。mipc2 八组八核全过。mipc3 新增八个
  阻塞发送者、256 条有序消息、接收方退出唤醒和跨核写权限检查，八组全过。
  mipc4 的 IPC、进程、Shell、桌面和普通启动通过。四核 Dev 完整程序测试在 20 秒
  到达 Unicode 规范化，未收齐标记。mipc5 单独限时 40 秒复测四核和双核 LAPIC
  程序及普通启动全部通过。含 WHPX IPC，尚未验证 KVM 或实机。

## M6 管道与归档并发

- 管道双向保留、失败回滚、共享偏移、EOF 与 EPIPE 已接入等待条件锁。任何调度核
  可以直接读写管道、查询 POLL 和读取或定位归档。描述符生命周期仍由 BSP 管理。
  锁内只做短状态变更，锁外复制。每个进程只运行一条线程，调用期间持有端点引用。
- `--shell --cpus 8 --timeout 45` 在专项归档内生成 512 个记录，16 个 ELF 子进程
  竞争共享偏移和一个管道。逐项核对去重、全核参与、满队列坏地址、整页回绕、
  最后端点关闭和回收。pipe1 的 6 组通过。pipe2 的 12 组中 9 组通过，3 组
  Shell 在 20 秒时尚未收齐旧有文件操作标记。pipe3 单独限时 45 秒重跑八核 Dev、
  WHPX 四核 Dev 和 Release 均通过。已覆盖桌面、窗口、串口和 FAT32 两次启动。

### M6 跨核块设备与 FAT32

- 直接探测、挂载和解绑限 BSP 启动线程。启动抢占后、发布 init 前启动单控制器服务。
  普通 BSP/AP 线程按 FIFO 提交整批读写和刷新，完成前不释放调用栈。取消等待后重查，
  设备忙时拒绝停止或重新探测。virtio-blk 的 MSI-X 唤醒等待者，已用索引确认完成。
  ATA 和无 MSI-X 的慢速轮询可休眠。
- 已打开的 FAT32 文件可在执行核读写和定位。卷所有权按 FIFO 交接，覆盖路径、版本、
  共享偏移和整个日志事务。保留单卷串行事务，路径管理与控制器命令仍在 BSP。
- blkq3 的 12 组通过，包括两种限速盘、错误批次后继续服务、PIC、串口、程序树、
  两次启动恢复、Files、Settings 和普通启动。blkq4 的八核 Dev ATA 和 Release
  virtio-blk 均通过两次启动，读写掩码均为 255。先前 20 秒限时的 Shell 执行未完，
  改为每次启动最多 45 秒，并在 init 回收且观察到空闲唤醒后检查原有全部断言。

### M6 xHCI 输入与绝对坐标

- `.\run.ps1 --usb` 接键盘与坐标板，`.\run.ps1 --usb mouse` 选相对鼠标。
  两种都关闭 i8042，原启动仍用 PS/2。控制器由 PCI 层独占，服务线程管理
  设备槽和 DMA 环，MSI-X 唤醒或定时轮询。支持单接口 USB 2 根端口设备，
  一个键盘和一个指针。外部集线器、SuperSpeed、组合设备、编号报告和实机待扩展。
- PS/2 与 USB 共用按键状态，HID 指针按描述符解析。INPUT_RAW 第三参数
  SCENE_INPUT_ACCEPT_ABSOLUTE 选择像素位置，原调用保留相对位移。事件大小未变。
- abs1 的等待样本缺字段已补齐，abs2 四组通过。usb1/2 首轮枚举与桌面通过。
  usb3 拔出后 QMP 已无输入目标，去掉不存在的松开事件，usb4 双桌面通过。
  usb5 两组 PCI 回绕和重启通过，usb6 最终 10 组通过。覆盖 STALL 后重新寻址、
  未完成端点清理、键鼠拔插、缩放、用户态接口和原始 PS/2 桌面。
  依据及限制见[USB 驱动](docs/zh/api/usb.md)和[验收](docs/zh/development/usb.md)。

### M6 PCI MSI、HDA 与 PCM 播放

- `.\run.ps1 --audio --wav .\sample.wav` 在启动归档内带入自己的 16 位 PCM WAV，
  终端执行 `play /share/input.wav`。普通启动不开音频。设备采集、复杂路由和实机待验。
- 45 号调用提供 8 个独立进程队列、背压、音量、排空和退出回收。BSP 工作线程混音，
  HDA 使用 16 页环和 MSI 或轮询。文件与管道经用户态线性插值。见[接口](docs/zh/api/audio.md)。
- 首轮发现 QEMU 退出时可能留下空长度，按固定输出格式验证后补写头部长度。
  加入有限预缓冲，避免刚启动的管道在首批数据后断流。aud1 两组通过，
  aud2 最终 12 组通过，包括四组 WAV 捕获、PCI、程序、Shell、两种键鼠和默认启动。
  另用普通双核 Dev、USB 和 `--wav`，实际键入播放命令，读回 4800 帧双声道。
  全部捕获均用文件后端。主机声卡未经听音。见[验收](docs/zh/development/audio.md)。

### M6 SATA AHCI 与故障恢复

- `.\run.ps1 --ahci-disk` 在独立的 ICH9 控制器 00:06.0 端口 0 上挂载同一份
  项目数据盘。默认 ATA，也可选 virtio-blk。禁止并发挂载同一盘。
  仅接管指定控制器，核验完整序列号、扇区和 LBA48。启动介质仍归 00:1f.2。
  当前为单命令、单盘，未覆盖 NCQ、多盘、热插拔或物理硬件。
- sata1 验证 MSI、轮询和读错误。sata2 最终四组通过，读错误和一次性写错误
  各触发一次复位与重新识别，并核对整盘。四核 Dev 和八核 Release 均恢复中断的日志。
  sata3 八组通过，包括 USB Files、串口、Shell、HDA、原有 ATA 和 virtio 以及普通启动。
  详见[块接口](docs/zh/api/storage.md)与[验收](docs/zh/development/pci.md)。

### M6 用户态服务的同步通信

- 保留邮箱 ABI。46 号调用提供 1 到 2048 字节[同步请求和一次性应答](docs/zh/api/process.md)，
  共用发送授权和跨核等待锁。请求存放在阻塞调用方栈，服务持有副本与令牌。
  进程退出、撤权、超时和循环请求会终止或拒绝等待，外部操作仍需服务确认。
- rpc1 两组和 rpc2 最终八组通过。覆盖八核并发、伪造身份、第三方回复、迟到回复、
  失败复制重试、撤权、服务异常退出、旧邮箱与 ELF64 进程树。普通双配置启动通过。
  下一步对可信服务开放受限设备接口，协议处理继续在用户态。

### M6 以太网、IPv4 与用户态网络服务

- `.\run.ps1 --net` 或 `--net e1000` 开启，终端用 `net info` 查看租约。
  内核调用 47 查询服务，48 仅授权启动的 netd。协议、ARP、DHCP、ICMP 和 UDP
  位于用户态，普通客户端通过请求访问。详见[接口](docs/zh/api/network.md)和[验收](docs/zh/development/network.md)。
- net1 暴露只验桌面的问题，net2 定位 QEMU 未填非合并接收计数，net3 双配置取租通过。
  net4 双驱动独立对端通过，net5 四组含广播重绑定、失租、重获和八核 USB。
  net6 十组含首包 ICMP 等待 ARP、72 轮 UDP、串口命令、图形键鼠、Shell 和双配置普通启动。
  专项用本机隔离对端，未验证外部网络与真机。

### M6 随机设备与域名解析

- 内核调用 49 从现代 virtio-rng 读取 1 到 256 字节，支持短读与复制失败重试。
  `--net` 自动附加 rng-builtin。独立镜像需手工提供该设备，缺少时 DNS 返回 -19。
- `net resolve example.org`、ping 和 send 支持主机名。UDP 客户端核对来源与问题，
  解压、跟随别名和重试。对端使用保留的 .test 名称。见[接口](docs/zh/api/network.md)。
- rng1 两组，dns1 两组，dns2 最终十一组均通过。含限速短读、两种网卡、
  MSI-X 与轮询、PCI、八核、USB、串口、桌面、Shell 无随机源与双配置普通启动。

### M6 TCP 与终端双向传输

- `net connect` 与 `net serve` 支持半关闭、管道和重定向，示例见[网络验收](docs/zh/development/network.md)。
  DNS 支持截断后通过 TCP 重试。连接归属、短读短写和资源上限见[接口](docs/zh/api/network.md)。
- tcp1 既有协议、tcp2 双进程本机测试通过。tcp3 发现部分确认后继续发新数据，
  修复为优先恢复缺口。tcp4 暴露测试早于服务发完 FIN 停机，补对端确认。
  tcp5 四组通过。tcp6 磁盘核验按大写短名修正，tcp7 四组含主机回环互通通过。
  tcp8 最终十一组含四组独立以太网、两组普通 COM1 主机 TCP 互通、桌面、Shell
  和双配置普通启动。尚未验证实机、完整 RFC 一致性、长时拥塞和公网。

### M6 用户态自动化执行网关

- 普通镜像启动 `aid`，服务 2 接收有版本的 [JSON 操作](docs/zh/api/ai-operation-protocol.md)。
  只读、试运行、复制到新文件和从白名单启动应用均走实际服务。复用现有 FAT32 修订、
  稳定读取和独占发布。内核负责服务身份和 IPC。模型不参与批准。
- 私有桌面端点只接收 aid 请求。显示完整路径、应用、请求 ID 与调用方，确认前排空输入。
  Ctrl+Enter 或点击 Allow 批准，Esc 拒绝。F10 可在调用方退出后回查最近 128 项。
  服务不允许 Shell、删除与覆盖，串口没有批准通道。现阶段审计只保留在内存。
- [验收](docs/zh/development/automation.md)记录于本地 build/verify/memory-20261229/aid3。
  12 组覆盖 PS/2、USB、确认超时与历史、双份 FAT 主机核对、八核 Shell、AHCI 重启、
  普通桌面、网络、串口、进程生命周期及双配置普通启动。独立模型和进程能力限制待实现。

### M6 独立离线意图模型

- `aid` 启动只读归档中的 `/bin/intent` 子进程。内核按映像身份限制为接收和回复，
  保留只读进程身份、CPU、时钟及退出。禁用主动通信、文件、设备、重定向和再启动。
  模型只返回编号和分数。网关映射为 [system.propose](docs/zh/api/ai-operation-protocol.md)。
  `ai suggest '打开计算器'` 只提案，`ai ask calculator` 仍须人工确认。
- [模型与验收](docs/zh/development/automation.md)采用本地样本，不访问外部服务。
  180 条训练样本，独立 40 条支持请求识别 37 条，另 3 条拒识。29 条负样本均拒绝。
  C 实现与 Python 逐条核对标签、分数和分差。范围为十类意图，表达式和路径单独输入。
- intent2 揭示超长参数登记次序与 COM1 早期通知竞争，已修正。intent3 最终 13 组通过，
  覆盖双配置 Shell、USB 与 PS/2 桌面、两种网卡串口、进程、IPC、AHCI、网络和普通启动。

### M6 ELF 动态启动

- [启动 ABI](docs/zh/api/runtime-linking.md)保留静态 ET_EXEC。内核识别 PIE 并选择
  `/bin/ld-scene`，加载器按广度优先解析系统库的精确 SONAME，完成七种 RELA、
  启动期 TLS、代码页与 RELRO 封闭。调用 50 仅授权本次加载，执行任何构造函数前失效。
  `calc '(1.5+2)*3' | cat` 通过两个库输出 10.5。每个进程独立映射，不共享物理页。
- [验收](docs/zh/development/user-programs.md)记录于 build/verify/memory-20261229。
  ld2 暴露样本名冲突，修正后 ld3 八组通过，含三种 Shell、USB 确认与普通启动。
  ld4 增加内核越界与重叠封页检查，双调度配置和八核 Shell 通过。
  新库改变归档索引，更新 files 全十项核对后，ld5 的 AHCI 与 virtio-blk 双启动恢复通过。

### M6 应用包与并列库

- 只读 `/bin/pkg` 嵌入同一链接器。按[包格式](docs/zh/api/runtime-linking.md)绑定来源，
  搜索包内 lib、私有版本库、用户库和系统库。每个身份的版本增量发布，回滚追加选择记录。
  安装不调用应用代码。CRC32 不提供发布者认证。包与普通用户应用权限相同，只运行可信程序。
- [操作](docs/zh/development/packages.md)可在 Terminal 试 `pkg install /share/units2.spk`
  和 `pkg run units 68 f c`。另有 `pkg check`、`list`、`versions`、`deps`、`use`、`rollback`。
  主机用 `tools/package.py` 打包，`--package` 导入只读归档。独立 distance 导入验证
  1000 m 到 km 及半英里到米、管道和所有安装字节。
- pkg1 覆盖普通串口与无屏、双配置 Shell 与文件测试。pkg2 覆盖 AHCI、virtio、PIC
  中断发布和重启恢复。新增归档项使 Files 画面预期过时，修正文件位置与行背景后，
  pkg3 的 USB 与 PS/2 图形、ATA 与 AHCI 双启动、普通启动共 6 组通过。
  数据只在项目内测试盘，实际介质掉电未验证。

### 2026-12-29 M6 接口发现与历史回归

- 51 号调用和 `abi [编号]` 报告内核实现情况。接口族 1.0 独立于系统发布版本。
  [开发基线](docs/zh/project/compatibility-policy.md)的 332 个常量、20 个结构和
  61 个导出通过检查。手动注入编号、字段偏移、原型和导出缺失均被拒绝。
- `compat/x86_64` 中 3 个静态 ELF 由 `7bf2113` 源码和旧运行库一次重建，
  使用 Clang/LLD 22.1.8、NASM 2.16.01。另保留 `09c9bad` 版 Release 计算器和
  units1 包。仅 `--shell` 校验摘要后加入测试归档。启动索引容量同步增至 128。
- Dev/Release 验证 2、4、8 核和 PIC 路径的旧程序、动态绑定与包运行，
  另测包恢复、用户程序、串口、无屏、USB 桌面和文件管理器。两配置均回到普通启动。
  尚需扩充历史应用和数据覆盖，持续关注稳定发布前的接口变更。

### 2026-12-29 M6 用户态工具链自举

- 普通终端可运行 [cc](docs/zh/development/native-compiler.md)，直接生成原生 PIE 和包。
  `--source FILE` 可携带源码到 `/share/input.c`。机内读写应用由现有 VFS 和 `pkg` 管理。
- Dev virtio-blk 和 Release 双核本地抢占 AHCI 上 `--toolchain --timeout 120`
  通过。两代编译器产物逐字节相等，跨构建的 3 个包摘要也一致。宿主独立核对目录、
  FAT 和包字节。含十组无效源码、冲突与错误退出、素数筛、管道和机内新增程序。
- 两次启动的文件与包回归、普通串口编译运行、无屏、四核 Shell、USB 文件管理器、
  USB 桌面与两个普通启动通过。只覆盖 C 子集，保留系统程序、内核和介质重建。

### 2026-12-29 M6 SDK 只读目录

- `newc` 挂载时建立分量索引，上限各 128 个普通文件和隐式目录。只读 VFS 目录
  支持相对路径、直接子项枚举和索引。宿主生成前检查路径和命名冲突。
- `/share/sdk/include` 包含现有 C 头文件，`/share/sdk/src` 保留六个命令的原文。
  `--programs` 验乱序和双向冲突，`--files` 验只读保护与相对路径，
  `--file-manager` 在 USB 和双核下逐层打开头文件目录。
  `scene.h` 按归档路径次序先于 `scene/`。接续机内预处理、类型和系统命令编译。

### 2026-12-30 M6 公共头、机内重建和并发加载

- 机内编译器读取 SDK 原始公共头，展开对象宏并解析条件包含、函数原型、定宽整数、
  结构与匿名联合，检查大小断言。自编译出的程序使用同一套声明，从原文重建并运行
  `cat echo ls pwd upper wc`。增加真实 ABI、18 个错误输入、重复重定向检查。
- 重编命令并发时发现 `pkg run` 因无关重定向误判整卷发生冲突。新增 ABI 1.1 调用 52
  [目录修订号](docs/zh/api/storage.md)。加载与依赖查询复核实际读取的目录，
  安装和切换仍用整卷条件发布。目录移动和缓存淘汰可导致保守拒绝。
- `--toolchain` 在 Dev、Release、双核本地定时器和 PIC/TSC 验过。Dev/Release
  自编译结果同为 78048 字节。两代逐字节相等，宿主验证全部 10 个包和安装副本。
  `--files` 检查别名、同长度改写和目录重建。四核 AHCI 和 virtio-blk 两次启动
  `--packages` 以管道控制并发时序，重写实际依赖会拒绝加载。另测历史程序、串口、
  无屏和 USB 桌面。保留完整 C、汇编、独立链接、系统构建与后续图形路线。

### 2026-12-30 M6 机内重建 Shell

- 基于 `e28886c`，机内编译器增加有界数组长度表达式、局部数组初始化和尾部补零、
  同类型指针差及表达式 `sizeof`。从原始 [sh.c](user/programs/sh.c) 重建独立包，
  保留 `/bin/sh`。见[操作说明](docs/zh/development/native-compiler.md)。
- 最初 sdk6 的外层运行器在 200 秒超时。两个来宾随后均完成回收，核对测试盘后
  关闭对应 QEMU。将自举超时调至 360 秒，完成时仍提前退出。
  `build/verify/memory-20261229/sdk7/` 的 6 组全部通过。Dev virtio-blk 和 Release
  双核本地抢占 AHCI 均核对 24 个错误输入、发布冲突、11 个包及安装副本。
  自举编译器 82144 字节，Shell 28896 字节，两配置的 11 个包哈希逐一相同。
  两盘各核对 41 项、1395 簇和双 FAT。另验普通串口、USB 桌面、双预设普通启动。
- 下一步可继续系统工具、汇编与独立链接。内核和启动介质仍依赖宿主工具。
  图形方向只做了接入调查。本机 QEMU 列出 `virtio-gpu-pci` 和 `virtio-vga-gl` 等设备。
  当时的 [PCI 独占](kernel/src/drivers/pci_driver.c)拒绝显示类设备。设计接管前需区分
  固件正在用的显示设备，保留原帧缓冲和失败回退。参阅
  [Virtio 1.2 GPU 设备](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)
  与 [QEMU 图形后端](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html)。
  2D 显示、3D 加速与 VR Shell 需分别验收。后续二维驱动进展见下文。

### 2026-12-30 M6 目标文件与机内链接

- 在 `fe3a97b` 上接入 [AMD64 ELF64 ET_REL](docs/zh/api/runtime-linking.md)。
  `cc -c SOURCE OUTPUT.o` 单独编译，`cc -o OUTPUT.spk NAME RELEASE INPUT.o ...`
  链接，按文件区分私有符号，支持跨文件全局变量。普通终端用法见
  [机内工具链](docs/zh/development/native-compiler.md)。尚无跨文件 C 原型检查。
- 自举编译器重建自身的目标文件并链接，结果与直接生成的 110816 字节包逐字节相同。
  Shell 使用自行编译的 C 字符串和内存库以及 NASM 生成的汇编目标。宿主从测试盘
  读取结果，核实实际导入项，再独立用 LLD 链接编译器、Shell 和两文件程序。
- obj1 两轮自举遇到测试定位错误。首条重定位引用局部符号，已改为根据符号表分开
  变更两种加数。obj2 的 Dev virtio-blk 与双核 Release 本地抢占 AHCI 均拒绝
  10 种目标记录变更、缺失入口、未定义或重复符号及输出冲突。
  6 个目标文件与 12 个包的哈希逐一相同。两盘各核验 52 项、2219 簇和双 FAT。
  普通串口和无屏模式均从两个目标文件链接并运行 `echo`。
  保留机内汇编、运行库和系统自主构建，继续图形硬件等后续工作。

### 2026-12-30 M6 机内 AMD64 汇编

- 基于 `8c1c827` 的 ELF 目标文件，`cc -a SOURCE OUTPUT.o [-D SYMBOL]` 支持
  [NASM 语法子集](docs/zh/development/native-compiler.md)。内部引用就地解析，
  外部调用留给链接器。保留完整宏、数据段和更大指令集。
- asm1 两轮 `--toolchain --timeout 420` 的 6 个汇编目标、6 个 C 目标和 12 个包
  哈希逐一相同。内存例程、两种运行入口及内核 `halt`、`descriptors` 和 `user`
  机器码、标签位置与可见性、外部调用均匹配 NASM。用两种内存目标分别链接的
  Shell 包逐字节一致。跨文件程序通过机内汇编的系统调用读取进程号。
  内核汇编仅做产物比对，仍由宿主构建启动内核。保留运行库和整机自举任务。

### 2026-12-30 M6 原版 libc 与静态启动

- 基于 `9d8fc63`，机内编译器支持文件级零初始化 `_Thread_local`、条件编译
  `#if defined`、TPOFF32 和 [静态 ELF](docs/zh/development/native-compiler.md)。
  用启动汇编和完整的原版 libc 源码重建 `/bin/cc`、`/bin/sh` 及跨文件 TLS 程序。
  原有包模式继续用系统运行库。未授予数据盘执行权限。
- tls1 的两组回归在 420 秒上限前未完成，查到 FAT32 顺序读写每次从头走链。
  每个打开文件现在按卷序号保留簇位置，写后仅在事务提交成功时更新。每次遍历复用
  一对 FAT 扇区并逐项校对。碎片跨簇、另一描述符截断重写、回滚、镜像损坏、
  版本耗尽和 82 个断电位置均在 `--block` 验过。
- `build/verify/memory-20261229/tls2/` 和 `tls3/` 共 14 组通过，原时限不变。
  Dev virtio-blk 与 Release 双核本地抢占 AHCI 首轮各核验 63 项和 2953 簇、
  29 个错误 C 输入、7 个错误汇编输入和 14 处损坏目标。6 个汇编目标、7 个 C 目标、
  12 个包和 3 个静态 ELF 哈希一致。LLD 另验静态和动态链接。换普通内核配置和
  全新测试盘，通过临时归档运行这些机内生成的静态程序，COM1 下重建的 Shell
  与前一轮逐字节一致。另验 ATA、文件及包重启、ABI、USB 与 PS/2 桌面及普通启动。
  宿主仍构建内核、其余用户程序和启动归档。后续保留完整工具链和图形硬件路线。

### 2026-12-30 M6 非 VGA 设备和二维桌面

- `.\run.ps1 --virtio-gpu` 运行[二维桌面](docs/zh/development/virtio-gpu.md)。
  缺省启动、固件帧缓冲和键鼠均保留。只有显式指定、无固件帧缓冲且非串口
  启动时才探测 1af4:1050、038000。共享现代 virtio PCI 传输，内核专用 DMA，
  桌面沿用 PRESENT，行复制完成后按矩形传输和刷新，控制命令逐一核对栅栏。
- 成功复位后保留像素，重建队列、路由和资源，再传整屏。不可恢复则退出桌面，
  同一个 init 只给新 Shell 一条新的串口输入路径。原有输入副本仍返回 EAGAIN。
  无法确认停机时保留 DMA 及 PCI 资源，不再使用这块设备，重启后才可重新分配。
- QEMU 读回计数器、终端字形、指针位置和中文文件。QTest 运行中复位后，四核
  USB 配置首帧和恢复各收 8、6 次 MSI-X，PIC 轮询均为 0。双显卡保留固件画面。
  缺设备、显存限制 1 MiB 和运行中关闭解码与主控时均实际执行 COM1 命令。
  显存不足返回 0x1201 后堆、页表、空闲页均恢复。保留 GPU 加速、三维合成、
  VR Shell、自举工具链和各项硬件扩展。当前输出为软件合成，指针由桌面绘制。
- `build/verify/memory-20261229/gpu6/` 共 16 组 Dev/Release 回归通过。另覆盖
  PCI、virtio-blk、网络、用户程序、普通桌面、显式串口、无屏和两个普通启动。
  早期 `gpu3/` 也验证了双核 AHCI 多窗口。已加 CI，未推送。

### 2026-12-30 暂停点与 VirGL 实验

- 已验收的实现停在 `3b61c00`。普通启动保持固件帧缓冲，显式
  `.\run.ps1 --virtio-gpu` 走二维驱动。后续图形实验未合入，路线图仍保留 GPU
  加速、三维合成与 VR Shell。自举部分接续 `6926e4a`。
- Windows QEMU 11.0.50 本机实验使用 `virtio-gpu-gl-pci` 和
  `-display egl-headless,gl=es`。来宾读到了两个能力集，VirGL v1 长度 308 字节。
  给 RGBA8 纹理增加 SCANOUT 绑定后，设备接受了显示输出。最后一次跟踪中
  第二次 TRANSFER_TO_HOST_3D 的栅栏未在两秒内完成，驱动复位后收到后续
  完成通知，串口出现 Desktop ready，但 QMP 截图返回 `no surface`。
  尚未验证稳定画面或渲染加速。继续时先对照宿主显示面与栅栏完成顺序，
  保留 DMA 同步和超时保护，按像素与交互验收。参见
  [QEMU VirGL 后端](https://github.com/qemu/qemu/blob/master/hw/display/virtio-gpu-virgl.c)
  和 [VirGL 渲染器对显示纹理的处理](https://chromium.googlesource.com/chromiumos/third_party/virglrenderer/%2B/refs/heads/master/src/vrend_renderer.c)。
- 本机 `build/verify/memory-20261229/virgl-3b61c00/` 暂存可重放的 `guest.patch`、
  驱动副本、`egl_dev.py`、串口与设备跟踪。已核对补丁能应用于该版本。
  目录由 Git 忽略，清理 build 会丢失实验材料。实验在独立启动树使用 Dev
  内核，不应以旧截图或临时镜像作为验收依据。
- 隔离原型后，`gpu-pause/` 的 Dev 二维驱动、Dev 普通启动、Release 普通启动
  三组通过。两种预设的最后一次构建均为普通配置。

## 2026-12-30 VirGL 离屏渲染和缩放

上面的直连显示实验保留作排障记录。现有实现使用标准 VGA 输出和单独的
`virtio-gpu-gl-pci`。从仓库根目录运行 `.\run.ps1 --virgl`，可加 `--usb`。
默认 `.\run.ps1` 和 `--virtio-gpu` 的路径保持独立。

- 新调用 53 仅授权桌面提交逻辑矩形。VirGL v1 上下文执行固定顶点与片元程序，
  矩形上传、绘制与读回分别等待栅栏，核对两个角后才写入 VGA。缩放和命中共用整数映射。
  失败时重建一次，无法恢复则隔离未复位设备，在原桌面上重试软件绘制。
- Windows 使用 EGL 和 QMP 交给 QEMU 的本机连接显示画面，不监听 VNC 端口。
  已在一次性磁盘上走实际启动函数，用隐藏 Tk 窗口验证终端、移动、点击与滚轮。
  本机 QEMU 11.0.50 仍打印两条 ANGLE 纹理诊断。详见[图形开发与验收](docs/zh/development/virtio-gpu.md)。
- `build/verify/vgl-20261230/` 中 `viewer-smp` 和 `viewer-loss` 分别验收四核 USB
  复位及 Release 轮询模式设备断开。两者都检查本机窗口通道、QMP 像素和中文文件读写。
  `scale-reset` 和 `scale-loss` 验收首次开机 150% 缩放时复位或断开、继续操作、重启恢复。
  `build/verify/memory-20261229/vglreg/` 有 12 组通过记录，覆盖双预设普通启动、
  用户程序、Shell、设置、USB、二维显卡及回退。新增 Linux Mesa/Xvfb CI 尚未在本机执行。
- `68f43f7` 完成输出采样。其后的窗口分层实现见下节。

## 2026-12-30 VirGL 桌面图层合成

- 调用 54 COMPOSE 在桌面权限下提交 1 至 12 个矩形。第一层定义损坏区域，
  后续层不能越界。先校验整份描述符快照，随后逐层校验用户内存、上传、绘制，
  最后读回一次并抽检。失败时保留原 VGA 画面，复位重放从第一层开始。
  实际程序按背景、八个窗口、界面和指针最多使用 11 层。装饰缓存内存不足时，
  桌面释放缓存并回到软件合成，应用仍使用同一套 IPC 和窗口提交协议。
- `build/verify/vgl-20261230/` 下 `layers-eight`、`layers-loss` 验证透明边角、
  阴影、八窗口下复位或停用设备，继续切换焦点、关闭窗口及重新运行 Shell。
  `layers-programs` 检查第二层地址错误、越界、保留位和后续显示。
  `layers-desktop`、`layers-ps2` 覆盖四核 USB 和 Release 设备失效后交互。
  `layers-scale-loss`、`layers-reboot` 各通过两次启动，覆盖 150% 下的失效或复位。
  此前一次 Dev USB 第二次启动在 Limine 加载归档处超时，未见内核启动标记，
  记录为 `layers-settings` 与 `layers-settings-limine`。复测通过，原因仍未确定。
- `build/verify/memory-20261229/layerreg/` 的 12 组 Dev 和 Release 回归全部通过，
  含普通启动、原二维路径、回退、应用与 Shell、桌面、设置、窗口及授权审查。
  ABI 校验覆盖 336 个常量、20 个布局、62 个导出和 5 份历史文件。Linux CI 尚待运行。
  读回和 VGA 复制仍在，尚无性能收益结论。下一项为三维变换、遮挡深度和空间命中。
  保留内核自举、真机、直接输出和 VR Shell 等路线图余项。

## 2026-12-30 VirGL 透视窗口切换器

- 运行 `.\run.ps1 --virgl`，按 F6 预览已有窗口。方向键、Tab、Shift+Tab、滚轮
  选择，回车或点击激活，Esc 取消。只列出已经提交画面的窗口，包含最小化窗口。
  预览期间校验进程身份，输入中断或授权审查会取消预览。原有桌面默认行为不变。
- 桌面专用调用 55 PROJECT 使用固定管线，支持带纹理的直立窗口、透视插值和 Z16
  深度测试。首次投影及设备复位时验证近处先画、远处后画的遮挡像素。鼠标命中
  使用物理像素中心和同一套顶点。保留原有读回及独立 VGA，尚无加速比结论。
- `build/verify/vgl-20261230/` 下 `quad-small` 验证无效几何、末层访问失败及
  2×2 逻辑画布的物理角点。`quad-final-eight` 在四核、USB、LAPIC 下验证点选、
  取消、恢复最小化窗口及八窗口预览中复位和重放。`quad-loss` 在 Release、
  PS/2、PIC、PCI 端口和 TSC 下断开渲染器，确认原焦点和应用可用。
- `quad-settings` 和 `quad-scale-loss2` 各两次启动通过，覆盖 150% 下的点选、
  复位或失效、配置恢复。首次 Release 启动 `quad-scale-loss` 停在 Limine 加载
  initramfs 的输出，`quad-scale-first-serial.log` 与上次 `layers-settings-limine.log`
  内容相同，未见内核串口标记。同一配置重试成功，尚未确定原因。保留 ANGLE 启动诊断。
- `build/verify/memory-20261229/quadreg/` 9 组回归全部通过，含 Dev 和 Release 普通
  启动、两条二维后端测试、窗口、USB 桌面、四核应用、授权审查和双核 Shell。
  ABI 校验覆盖 337 个常量、21 个布局、62 个导出和 5 份历史文件。Linux CI 待运行。
  后续先定位偶发启动停顿，保留自主重建、直接输出、自由视角、立体显示、跟踪与 VR Shell。

## 2026-12-30 普通内核的机内汇编与重启

- 从 `441a927` 恢复，默认 Dev 基线通过。对先前 Limine 在最后一个模块后偶发停顿，
  用独立 Release 介质副本共冷启动 17 次，含 QTest 端口开关和 USB 输入对照，
  均到达桌面。日志在 `build/verify/vgl-20261230/boot-_glhaeh2` 与
  `boot-v95kwnhj`。未复现，原因未定，保留此前失败记录。
- 机内汇编器支持普通内核实际使用的宏、重复、常量表达式、短分支放宽和只读代码地址表。
  `smoke --toolchain` 逐项核对 9 份 NASM 参照、80 个向量及 18 个错误汇编输入。
  按 CMake 清单替换普通内核全部 7 份汇编目标，保留宿主 Clang 的 C 目标。宿主 LLD
  重链接后，内核入口、4 个装载段头及其字节均与原版一致。用该内核和机内静态程序
  启动，重建 7 份汇编目标及 Shell，两代产物逐字节一致。
- `build/verify/memory-20261229/asmreg/` 下 8 组回归全部通过。Dev 覆盖 virtio-blk
  自举、四核应用、四核 USB 桌面和普通启动。Release 覆盖双核 AHCI 自举、双核 Shell、
  窗口和普通启动。Linux CI 待跑。接续机内内核链接、内核 C 编译和启动介质重建，
  保留其他系统命令及直接输出、立体显示、跟踪与 VR Shell 等工作。

## 2026-12-30 机内静态链接普通内核

- 在 `72bf2b1` 基础上，`cc -kernel` 直接读取 AMD64 目标或 System V `ar` 归档，
  从原始节表和符号重建四段布局，解析 64、PC32、PLT32 和 32S 重定位，检查 Limine
  边界标记。运行 `python tools/scenectl.py run --kernel-sdk` 后，在终端用
  `cat /share/sdk/kernel.sh` 核对输出均空闲，执行 `sh -e < /share/sdk/kernel.sh`。
  `sh -e` 隐藏提示符且遇错即停。当前 72 个 C 目标由宿主 Clang 编译，归档不预链接。
- 自举第二轮使用机内编译器和 Shell 重建全部 7 个汇编目标，生成 `/data/kernel.elf`。
  新增 12 组拒绝链接或覆盖测试。第二轮日志、盘为 `toolchain-second-boot.log`、
  `toolchain-second-boot.raw`。LLD `-O0` 保留常量顺序，去除节目录与尾部元数据后，
  机内 ELF 逐字节一致。第三轮从 `bin/scene-kernel-native.elf` 启动并验收 USB 桌面。
- Dev virtio-blk 自举见 `build/verify/vgl-20261230/klink-dev2.log`，内核 279816 字节。
  `build/verify/memory-20261229/klinkreg/` 6 组回归通过，含 Release 双核 AHCI 自举
  （271624 字节）、四核应用、Dev 四核 Shell、串口与两种普通启动。单独检查 6 个
  内核文件，54 处头部及装载段变异均被拒绝。Linux CI 待跑。接续机内启动归档、
  内核 C 编译及完整介质重建。

## 2026-12-30 机内生成并启动 newc 归档

- `677dde9` 后新增 `mkinit`。普通终端可执行 `mkinit /data/boot.cpi`，按
  `/share/sdk/boot.list` 生成归档。自定义清单与替换语法见
  [用户程序](docs/zh/development/user-programs.md)。同一卷版本下读取源文件，
  跟踪版本的私有文件独占发布。输出已存在时拒绝覆盖。现阶段上限 16 MiB。
- C 编译器新增 `<<=` 和 `>>=`。机内从原始源码构建并静态链接 `mkinit`，第二轮再建
  逐字节相同。归档测试覆盖 20 组错误及冲突输入、乱序清单、无末尾换行、空文件和实际替换。
  第三轮由 Limine 直接加载机内内核及 `bin/initramfs-native.cpio`，验证 USB 桌面和读写。
- `build/verify/vgl-20261230/` 中 `mki-dev3.log` 与 `mki-release1.log` 均通过。
  Dev virtio-blk 和 Release 双核 AHCI 的 74 个归档文件与宿主参照逐字节一致，
  各为 6848452 和 5960156 字节。普通 Release 串口直接运行 `mkinit` 输出 5872236
  字节，再运行拒绝覆盖，核对原归档及 FAT 双份副本通过（`normal-archive.log`）。
  `build/verify/memory-20261229/mkifiles/` 下 Dev 双核文件系统、Shell 及普通启动通过。
  Linux CI 未跑。仍需在机内编译内核 C 和其他系统程序，并独立构建完整启动介质。

## 2026-12-30 在机内编译两份内核 C 源码

- `run --kernel-sdk` 的脚本使用 `cc -c SOURCE OUTPUT.o -ffreestanding` 编译原版
  `kernel/src/boot/ranges.c` 和 `common/memory.c`。头文件直接取自源码树。
  对应两个宿主目标不再装入 SDK 归档。普通启动和第二次启动的汇编对照不变。
- 支持 `_Bool`、`volatile`、文件级非负具名枚举和目标头常量。修正内置宏的起始位置，
  移除成功的 `_Static_assert` 遗留的提示字符串。用户模式和内核模式的 `mem.o`
  逐字节一致，静态 Shell 和 `mkinit` 重建一致。
- 第二次启动用内核即将使用的目标运行 `spans`，覆盖地址空洞、重叠、溢出及内存复制，
  验收 7 个编译错误。宿主检查导出、依赖和重定位，独立用 LLD 核对全部装载字节。
  第三次启动使用机内生成的内核和启动归档，USB 键鼠、窗口、终端和中文路径通过。
- 本机 `build/verify/memory-20261229/kccreg/` 有 Dev virtio-blk 和 Release 双核
  LAPIC AHCI 自举、Dev 双核文件系统与 Shell、Release 四核程序及两组普通启动，共 7 项通过。
  普通 Release SDK 另验初代编译器及 LLD，两个 C 目标与机内重建编译器产物相同。
  Clang 已核对 24 和 7424 字节的布局，Linux CI 未运行。还需替换其余 70 个 C 目标，
  直接链接路径已用 12 个，接续有序输入清单，保留归档与参数方式和失败时不发布的检查。

## 2026-12-30 有序链接清单、机内 UTF-8 和启动画面

- `cc -kernel /data/kernel.elf @/share/sdk/kernel.rsp` 接受 LF 或 CRLF 路径清单，
  可与直接参数混排。多个输入共用已映射空间，保留版本检查、两轮相同快照与 128 个目标上限。
  脚本当前展开 16 个路径，涵盖 7 个汇编、4 个 C 目标和 5 个有序归档。
- 新增完整无符号 64 位整数范围及 `UINT32_C`、`UINT64_C` 的单个无后缀整数形式。
  直接编译公共 `utf8.c` 与内核 `framebuffer.c`，运行同一批目标检查损坏或截断的编码、
  四字节标量、颜色、行距与行尾保护。检查 10 项编译错误、8 项清单错误及原有链接错误。
- 本机 `build/verify/vgl-20261230/` 中 `seed-four.log`、`four-dev1.log`、
  `four-release1.log` 通过。初代与两代机内产物的四个 C 目标逐字节一致。
  两种配置均用 LLD 单独核对正常 79 个和边界 128 个输入的链接结果。空目标的空节
  仍能改变对齐填充，要用相同输入核对。Dev virtio-blk 和 Release 双核 LAPIC AHCI
  均从机内链接内核和 newc 归档启动并通过 USB 桌面。Linux CI 未运行。
- 仍有 68 个 C 目标依赖宿主，接续 ACPI 表读取所需的紧凑结构和同目录私有头，
  保留普通启动、汇编对照、独立的 LLD 比较和失败路径验收。

## 2026-12-30 机内编译 ACPI 查表和 HPET 时钟

- 原版 `acpi.c`、`hpet.c` 及其公私头已加入 SDK。清单为 20 个路径，
  6 个 C 目标、7 个汇编目标和 7 份剩余宿主目标归档。支持同目录私有头、
  结构定义的 `__attribute__((packed))`、常量位移和按位运算。
- `spans` 使用机内的查表和地址检查，按字节构造未对齐 RSDT 和 XSDT，覆盖表校验和、
  64 位越界项与截断。检查 17 项编译错误。宿主检查 HPET 的三项私有数据与外部符号，
  第三次启动强制核对 HPET 稳定、APIC 和 PCI ECAM，保留 USB 键鼠和中文路径验收。
- 本机 `build/verify/vgl-20261230/` 的 `seed-six.log`、`six-dev1.log`、
  `six-release1.log` 通过。6 个机内编译的 C 目标与初代逐字节相同，
  79 和 128 个输入的两组链接均匹配 LLD。Clang 布局检查已跑，Linux CI 未执行。
- 第二次启动有 74 个运行文件、21 个 SDK 新文件和 33 个验收文件，
  恰好占满 128 个索引槽。接续扩充内核启动归档索引、宿主和机内打包边界，
  增加满容量与超限验证，再继续其余 66 个内核 C 目标。

## 2026-12-30 扩充启动归档和打包容量

- 内核、宿主和机内 `mkinit` 共享 `include/scene/newc.h`。索引容纳 512 个文件、
  256 个隐式目录。清单 64 KiB，路径仍最多 126 字节，机内归档仍最多 16 MiB。
  生产内核只保留静态索引，模块内容不复制。本次扩大静态索引约 17 KiB。
- `--programs` 分别验证最后有效项、超限文件、超限目录和回滚。自举第二次启动
  实际挂载满容量归档，机内从 50872 字节反序清单生成 `FULL.CPI`，宿主逐字节比对。
  再按运行清单生成 75 个文件的 `BOOT.CPI`，第三次启动没有附带容量用例或 SDK 可选输入。
- 本机 `build/verify/vgl-20261230/newc512-*.log` 及
  `build/verify/memory-20261229/newc512/` 中 9 项通过。覆盖 Dev virtio-blk 和
  Release 双核 LAPIC AHCI 三次启动、两组程序与文件测试、Shell 和两组普通启动。
  宿主另验文件或目录超限拒绝。Linux CI 未运行。接续机内编译其余 66 个内核 C 目标，
  注意编译器拼接单文件已接近 128 KiB，优先保留原始分文件布局和完整预处理检查。

## 2026-12-30 原始源码目录自编译

- 宿主与机内使用同一个 cc.c 入口。启动归档保留 /share/cc.c 和 /share/compiler/
  下的 11 个原始文件。机内预处理器按包含方目录逐层解析双引号路径，
  记录文件和行号。每个文件仍限制 128 KiB，合计原始输入小于 256 KiB。
- 两个同名头在不同目录下展开，合计源码超过 140000 字节。验收程序实际运行，
  并检查私有头无导入权、越界路径拒绝和嵌套头诊断。第二轮机内再次构建静态
  cc、sh、mkinit，宿主逐字节比对，两套配置均以 86 个文件的机内归档启动桌面。
- 本机 build/verify/memory-20261229/tree2/ 下 7 项通过，覆盖 Dev virtio-blk
  和双核 LAPIC Release AHCI 自举、两种普通启动、四核程序、文件与 Shell。
  新增 compiler 后文件回归首次因 width.bin 旧序号返回 83，修正期望后另跑
  Release 双核 AHCI 文件回归通过，见 build/verify/vgl-20261230/tree-files2.log。
  Linux CI 未运行。还剩 66 个内核 C 目标，接续 MADT 解析和中断路由。

## 2026-12-30 MADT 拓扑和核心 IRQ 自举

- `cc` 支持末尾柔性数组、16 字节成员对齐、结构赋值、块内复合字面量、局部结构
  初始化、函数指针、间接调用和有界 switch。保留原版 arch.h、irq.h、madt.h。
  MADT 表解析和核心注册表直接用原始源码生成 `madt.o` 与 `irqcore.o`，汇编入口仍为
  `irq.o`。内核清单共 23 个路径，含 8 个 C 目标、7 个汇编目标和 8 个宿主归档。
- `routes.c` 把同一批目标链接到用户进程，验收 APIC、x2APIC、两个 IOAPIC、
  15 处单独损坏、截断、重复解析、注册回滚、回调和状态恢复。CI 加入 Clang 布局检查。
  第三次启动验证 IRQ 注册、实际 CPU 数和 APIC，再用 USB 输入交互。
- `build/verify/vgl-20261230/madt-*.log` 中两次普通 SDK 构建和 Dev virtio-blk、
  Release 双核 LAPIC AHCI 自举通过。8 个内核 C 目标及两种构建的初代、重建版
  编译结果逐字节一致。79 与 128 项链接均与 LLD 核对，机内启动归档和桌面通过。
  `build/verify/memory-20261229/nativeirq/` 另 6 项通过，两种 SMP 配置、PIC 键鼠、
  Dev 和 Release 普通启动。Linux CI 未运行。
- 还剩 64 个宿主内核 C 目标。接续键盘状态与 PS/2 协议，需支持按 ABI 返回键盘事件、
  推断局部数组长度和静态只读数据。保留 USB 并加验机内内核的 PS/2 桌面。

## 2026-12-30 按键、PS/2、COM1 和 PIT 自举

- 机内编译键盘状态、PS/2 控制器、键鼠协议及两个设备驱动、COM1 串口和 PIT。
  普通内核共 72 个 C 目标，现有 16 个由机内从原始源码生成。另有 7 个机内汇编目标，
  余下 56 个 C 目标放在 12 个宿主归档中。清单共 35 个路径。
- 机内 cc 增加寄存器与隐藏结果指针两类结构返回、局部数组长度推断、局部静态
  只读字节数组和内核字节端口指令。链接错误按对象路径或全局 link 报告。
  `devices.c` 的 Clang 和机内两半在同一用户进程双向调用，验证 8、16、5、24 字节
  结果、按键重复、Pause、LED 超时重试和滚轮、侧键与溢出包。48 个错误输入均被拒绝。
- `build/verify/vgl-20261230/ps2-seed2.log` 和 `ps2-dev2.log`、`ps2-rel2.log`
  通过。初代和 Dev virtio-blk、双核 Release LAPIC AHCI 自举生成的 16 个目标相同。
  每套自举运行 5 次，最后三次使用同一份机内内核和归档验收 COM1、PS/2、USB，
  分别保留 toolchain-serial-boot.log、toolchain-ps2-boot.log 和 toolchain-usb-boot.log。
  `build/verify/memory-20261229/nativeps2/` 的 8 项独立回归通过。Linux CI 未运行。
- 后续接续日志、串口编辑、时间戳和本地定时器等内核单元。保持 Clang 双向校验，
  不将用户进程协议测试代替实际设备启动。内核仍有宿主依赖，完整自举未完成。

## 2026-12-30 日志、串口控制台与时钟自举

- 机内从原始目录编译 log、console、tsc、clock 和 local_timer。普通内核已有
  21/72 个 C 目标和全部 7 个汇编目标由机内生成，清单 40 项，余下 51 个 C 目标由宿主提供。
- 支持匿名结构、局部静态常量字符串数组、逗号分隔声明、CPUID、带前后 LFENCE 的 RDTSC
  和 32/64 位原子读写与比较交换。timing.c 在用户进程链接同一份 tsc.o，覆盖比较失败回写、
  时间校正、频率容差和本地定时器舍入。58 组错误输入均被拒绝。
- `build/verify/vgl-20261230/clock-seed1.log`、`clock-dev1.log`、`clock-rel1.log`
  通过。初代与两套自举的 21 个 C 目标逐字节一致。Dev virtio-blk 和双核 Release LAPIC AHCI
  各运行 6 次。后 4 次使用同一份机内内核及归档。第三次直接关闭 Q35 HPET，核对 TSC
  实测频率、单调时钟和 COM1，保留 toolchain-tsc-boot.log。再恢复 HPET，验收 COM1、PS/2
  和 USB。QEMU 报 TSC 非 invariant，未验证真机变频。
- `build/verify/memory-20261229/nativetime/` 的 8 项独立回归通过，包括四核 TSC 和本地调度。
  Linux CI 未运行。下一批接续内存锁、slab 和定时队列，保留宿主依赖项的准确计数。

## 2026-12-30 内存锁、slab 和定时队列自举

- 新增 `guard.c`、`slab.c`、`timer_queue.c`。普通内核现有 24/72 个机内 C 目标、
  7 个机内汇编目标和 48 个宿主 C 目标。普通清单共 45 项，按源文件路径核对归属。
- 机内 cc 支持单参数宏和嵌套实参、long long、类型对齐、带比较与逻辑运算的有界静态断言、
  原子取值加法及 64 位位扫描。timing.c 覆盖 64 个位位置、32/64 位回绕、宏转发和
  原始 slab 缓存宏。66 个错误输入被拒绝。
- `build/verify/vgl-20261230/alloc-seed2.log`、`alloc-stress1.log`、`alloc-dev1.log`、
  `alloc-rel1.log` 通过。初代与两套自举生成的 24 个 C 目标相同。
  Dev virtio-blk 和双核 Release LAPIC AHCI 各 9 次启动。第三至五次由 LLD 链接机内目标
  与原有测试代码，覆盖 slab 回收、定时队列扩容与取消、四核 TSC 下的并发分配、抢占与迁移。
  日志为 toolchain-heap-boot.log、toolchain-thread-idle-boot.log 和 toolchain-smp-boot.log。
  最后四次仍用机内链接的内核及归档验收双时钟、COM1、PS/2、USB。Linux CI 未运行。
- 后续接续普通可写初始化数据、内核堆和输入队列。保持原始内核源码、重定位检查和
  自举重启验收，保留尚未消除的宿主依赖。

## 2026-12-30 可写初值、内核堆、输入及启动归档索引自举

- 机内 cc 为文件级整数生成可写 `.data`，用户链接器处理局部、跨文件和直接编译的
  可写初值。PIE 将其放在 RELRO 页之后，静态 ELF 将其放在可写段首部，尾部补齐后再放 BSS。
  新增八进制整数、嵌套成员指定初始化，73 组错误输入被拒绝。保留 TLS 显式初值限制。
- 新增原版 `heap.c`、`input.c`、`initramfs.c`、`text_input.c`。普通内核共
  28/72 个机内 C 目标、全部 7 个汇编目标、44 个宿主 C 目标，清单共 49 项。
- `build/verify/vgl-20261230/data-seed1.log`、`data-stress1.log`、`data-dev1.log`、
  `data-rel1.log` 通过。初代和两套自举的 28 个目标逐字节一致。静态和 PIE 反序链接后
  核对所有初值与对齐，运行验证读写、跨文件共享、同名私有符号和 TLS。
- Dev virtio-blk 及双核 Release LAPIC AHCI 各 12 次启动。第三至八次为 LLD 链接的
  专项内核，在 heap、thread-idle、smp 后加 programs、thread-wait 和 text-input。
  `toolchain-programs-boot.log` 覆盖归档满容量及回滚，`toolchain-thread-wait-boot.log`
  覆盖输入订阅与唤醒，`toolchain-text-input-boot.log` 覆盖 PS/2 文本。最后四次仍从机内
  内核和归档启动。Linux CI 未运行。
- 接续原版 ELF 加载器和私有区域，补齐调用参数与常量表达式所需能力。继续核对内核、
  应用及启动归档，保持普通启动和键鼠桌面。

## 2026-12-30 ELF 加载器与私有内存区域自举

- 机内 cc 支持最多 12 个显式标量或指针参数，直接和间接调用均可将溢出参数放入栈。
  与 Clang 双向核对窄值、指针、高位、隐藏结果地址、嵌套调用和栈对齐。
  静态断言和整数初值按目标的 32/64 位整数规则计算，数组长度仍使用原来的范围检查。
  文件级 `static const` 整数初值进入只读节，`sizeof` 的字符串操作数不占用运行时空间。
- 新增原版 `elf.c` 和 `regions.c`，普通内核的清单共 51 项，含 30/72 个机内 C 目标、
  全部 7 个机内汇编目标和其余 42 个宿主 C 目标。核对线程指针常量及其对齐、解释器路径和重定位。
- `build/verify/vgl-20261230/elf-seed3.log`、`elf-stress1.log`、`elf-dev1.log`、
  `elf-rel1.log` 通过。两套自举的 30 个 C 目标和初代编译器的产物逐字节一致。
  Dev virtio-blk 和双核 Release LAPIC AHCI 均通过 82 组错误输入及 12 次启动。
  programs 检查错误映像、旧程序、TLS 保护页、分配回滚、地址冲突、匿名页隔离及 NX。
  最后四次直接使用机内链接的内核和运行归档，覆盖两种时钟、COM1、PS/2 和 USB。Linux CI 未运行。
- 接续原版物理页分配器，需实现结构按值传参和文件级结构数组初值。保留原始分配策略、
  保留区及耗尽回收测试，继续核对普通启动、程序和键鼠桌面。

## 2026-12-30 物理页分配器与结构传参自举

- 原版 `physical.c` 直接在机内编译。清单仍为 51 项，含 31/72 个机内 C 目标、
  普通内核全部 7 个机内汇编目标和剩余 41 个宿主 C 目标。
- 机内 cc 支持固定结构按值传入，寄存器不足时整份结构入栈，后续标量可用剩余寄存器。
  文件级结构和定长数组支持嵌套整数初值。独立核对低端 1 MiB 保留范围、63 个空槽和数量初值。
  Clang 互调测试覆盖隐藏结果地址、紧凑结构、16 字节对齐和独立副本。
  `phys-seed2.log` 暴露的 `.rodata.cst16` 链接失败已修复，验收正常及截断的只读常量节。
- `build/verify/vgl-20261230/phys-seed3.log`、`phys-stress1.log`、`phys-dev1.log`、
  `phys-rel1.log` 通过。初代和两套自举的 31 份 C 目标完全一致。Dev virtio-blk 和双核
  Release LAPIC AHCI 各通过 90 组编译诊断和 13 次启动。第三次为新增的 physical，
  检查保留区、位图、对齐连续分配、碎片、原子释放及耗尽恢复。另跑双核 address-space。
  最后四次仍用机内内核和运行归档，覆盖两种时钟、COM1、PS/2 和 USB。Linux CI 未运行。
- 接续原版 x86-64 页表管理。需保留私有目录层级，处理组合条件和 CR3、INVLPG，
  单独编译带测试条件的页表目标，避免在普通内核中引入测试接口。

## 2026-12-30 x86-64 页表和私有根自举

- 机内从原版 `kernel/src/arch/x86_64/paging.c` 生成普通 `PAGING.O`。清单 52 项，
  普通内核含 32/72 个机内 C 目标、全部 7 个机内汇编目标及 40 个宿主 C 目标。
  支持 CR3 读写和 INVLPG，组合 defined 条件，以及独立编译的单个 `-D SYMBOL`。
  带前导 `../` 的私有头只在独立编译且解析不越出 `/share/sdk/src/` 时允许。
- 第二次启动在普通内核链接完成后，由同一份机内编译器另编 `PTSPACE.O`、`PTPROG.O`，
  仅分别用于 address-space 与 programs。检查机内三份目标的符号、节、重定位和指令所属函数。
  普通目标无测试符号，检查器拒绝误用普通目标替换任一测试目标。
- `build/verify/vgl-20261230/pt-seed1.log`、`pt-stress1.log`、`pt-dev1.log`、
  `pt-rel1.log` 通过。初代和两套自举的 32 个 C 目标及两个页表测试目标逐字节一致。
  Dev virtio-blk 与双核 Release LAPIC AHCI 各通过 99 组编译诊断和 14 次启动。
  新增第四次启动 `toolchain-address-space-boot.log`，覆盖共享分支同步、私有映射回滚、
  跨页复制与抢占。四核验证远程 TLB 失效与页帧复用。普通机内内核和归档通过双时钟、
  COM1、PS/2 和 USB 桌面验收。Linux CI 未运行。
- 接续 SMP 启动、远程失效和跨核任务，需补布尔原子读写与 SFENCE。保持普通启动及桌面，
  后续继续扩充内核与系统工具的原版源码覆盖。

## 2026-12-30 机内构建多核启动和线程调度

- 沿用原始 `smp.c`、`parallel.c`、`thread.c` 和内部头文件，机内已编译普通内核
  35/72 个 C 目标和全部 7 个汇编目标。清单 53 项，保留 37 个宿主 C 目标。
  机内编译器支持单字节布尔标志、原子交换、取值减法和按位或、32 位位扫描、
  SFENCE、局部只读整数表、文件级数组长度推断及 `static _Noreturn`。
- `build/verify/vgl-20261230/smp-seed1b.log`、`smp-timing1.log` 和两套自举比对通过。
  初代和两套自举的 35 个生产目标及 3 个专项目标逐字节相同。单独验证误换为普通目标时
  三种专项测试均被拒绝。多核测试专用 `THRSMP.O` 带等待窗口回调，普通 `THREAD.O` 无测试依赖。
- `smp-stress1.log` 通过无 HPET 四核并发和等待唤醒后，因漏列抢占测试汇编停下。
  补齐仅限测试的清单后 `smp-stress2.log` 通过抢占、协作线程、本地定时器和程序专项。
  `smp-dev1.log` 与 `smp-rel1.log` 分别为 virtio-blk Dev、双核 LAPIC AHCI Release。
  各 109 组编译诊断、16 次启动。十次 LLD 专项含 96 个工作线程、加权抢占、跨核等待、
  远程 TLB 同步及用户程序。最后四次直接用机内内核和运行归档验收双时钟、串口与键鼠桌面。
  Linux CI 未运行。
- 接续原始 `context.c`，补上下文对齐、初始浮点映像、控制寄存器和抢占状态验收。

## 2026-12-31 机内构建线程上下文

- 普通内核 `context.c` 交给机内编译器生成 `CTXCORE.O`，与机内汇编的 `CONTEXT.O` 配套。
  当前覆盖 36/72 个普通内核 C 目标和 7 个汇编目标，55 条清单路径，仍需 36 个宿主 C 目标。
  支持 `offsetof` 嵌套成员、文件级定义对齐、数组下标指定初值、读 CR0 和 CR4 及写控制寄存器
  后初始化浮点现场的组合模板。保持原版内核文件和用户 ABI。
- `build/verify/vgl-20261230/ctx-seed1.log`、`ctx-stress1.log`、`ctx-hw1.log` 通过。
  初轮全量验证发现 layout 新增数组后参照布局过期，独立核对两个 FAT32 盘上的整页，
  更新宿主的字节参照并增加 BSS 长度检查。初代和两套自举的 36 个普通及 3 个测试目标一致。
  改动初始浮点映像末字节、MXCSR、节对齐或恢复指令的四种反例均被拒绝。
- `ctx-dev2.log` 虚拟块设备、`ctx-rel2.log` 双核 LAPIC AHCI 各 125 组诊断和 17 次启动。
  十一次 LLD 专项新增 `toolchain-process-boot.log`，验证 x87、MMX、XMM0–15、FS、GS、
  用户态异常隔离和资源回收。Dev 默认 TCG 仍对 DIVSD #XM 与 LDMXCSR #GP 告警。
  Release 追加 `--accel whpx`，只在进程测试使用硬件加速，两轮均严格收到两种异常。
  WHPX 报性能监控不可用及忽略向量 0 请求，串口验收通过。KVM 和 Linux CI 未运行。
  最后四次机内产物普通启动覆盖双时钟、COM1、PS/2 和 USB 桌面。
- 接续异常与中断分发，保留普通入口表、用户态故障处理、原版驱动和测试变体的边界。

## 2026-12-31 机内构建异常和中断分发

- 机内编译 `exceptions.c` 和 `interrupts.c`，接入原始异常、IRQ 与消息中断入口表。
  普通内核为 38/72 个机内 C 目标、7 个机内汇编目标及 34 个宿主 C 目标，清单仍为 55 项。
  编译器支持读 CR2、保存 RFLAGS 并关中断、开关中断及按目标整数提升的 `UINT8_C` 和 `UINT16_C`。
- `build/verify/vgl-20261230/idt-seed1.log` 和 `idt-stress1.log` 通过。初代和两套自举的
  38 个普通及 5 个专项目标逐字节一致。误用普通目标替代任意专项目标都被拒绝。
  `IDTIST.O` 仅给断点测试设置 IST4，`INTSPIC.O` 仅在强制 PIC 时禁用 APIC 初始化。
  普通 `IDT.O` 验证内核缺页和线程保护页的地址、写入类型和权限。异常测试等完整报告再退出。
- `idt-dev1.log`、`idt-rel1.log` 各 132 组编译诊断和 21 次启动，含 15 次 LLD 专项。
  8259A PIC 回退用 PIT 抢占和键盘唤醒。四核无 HPET 检查远程失效与抢占。Dev 使用 virtio-blk
  和 TCG，两种 SIMD 异常沿用已知告警。双核 LAPIC AHCI Release 的进程测试用 WHPX 严格通过。
  COM1 双时钟、PS/2 和 USB 桌面均使用机内内核和归档。Linux CI 和 KVM 未运行。
- 接续 APIC 和每核描述符，需支持 MSR、读写 EAX 的 CPUID 模板和二维数组。

## 2026-12-31 机内构建每核描述符和 APIC

- 机内编译原版 `descriptors.c` 与 `apic.c`。普通内核为 40/72 个机内 C 目标、7 个机内汇编目标
  和 32 个宿主 C 目标，清单 56 项。编译器支持固定行宽的二维数组、按行寻址、嵌套初值、
  函数参数和回调，以及读写 EAX 的 CPUID、RDMSR 和 WRMSR 模板。内核源文件保持不变。
- `build/verify/vgl-20261230/apic-seed1.log` 和 `apic-stress1.log` 通过。两套自举的 40 个普通目标和
  5 个专项目标与初代逐字节相同，误换测试目标均被拒绝。核对 GDT 目标的 16 字节对齐、每核
  四个 IST、辅助 CPU 启动栈布局，检查 APIC 目标的指令归属。Clang 语法检查和 143 个编译错误用例通过。
- `apic-dev1.log` 和 `apic-rel1.log` 各 23 次启动。新增八槽位下的本地定时器投递、排空、PIT 恢复
  和 PCI MSI-X、xHCI 测试。Dev 单核 virtio-blk TCG 有两项已知 SIMD 告警，Release 双核
  AHCI LAPIC 的 WHPX 进程测试两轮都交付 #XM、#GP。四核无 HPET 和两种桌面均通过。
  Linux CI、KVM 与真机未运行。PCI 和 xHCI 驱动仍由宿主编译。
- 接续 PCI 配置、枚举与块设备。注意架构、驱动和测试目录各有 `pci.c`，按完整源路径匹配。

## 2026-12-31 机内构建 PCI、ATA 和块请求服务

- 普通内核 45/72 个 C 目标及全部 7 个汇编目标由机内构建，27 个 C 目标仍由宿主构建。
  清单 60 项。按 CMake 源路径区分架构、驱动与测试的 `pci.c`，不改动原版内核代码。
  机内编译 PCI 配置、枚举、资源管理、ATA 和块服务。编译器新增 16/32 位端口输入输出、
  具名联合和联合变量、柔性表头存储、结构条件表达式和嵌套首成员零初始化。
- `build/verify/vgl-20261230/pci-seed1.log`、`pci-stress1.log`、`pci-dev1.log` 和 `pci-rel1.log`
  均通过。45 个普通 C 目标和 7 个专项目标在独立构建和两套自举间逐字节一致，拒绝错换。
  Dev virtio-blk 和 Release 双核 AHCI 各 155 个编译诊断、27 次启动，含 21 次 LLD 专项。
  四核 ATA 和双核 virtio-blk、AHCI 覆盖慢写取消、刷盘回读、82 个 FAT32 中断点和整盘比对。
  后两者另验读写故障恢复。Release WHPX 两轮 #XM 和 #GP 严格通过，Dev TCG 保留已知告警。
  用同一对机内产物验收两种时钟下的 COM1、PS/2 与 USB 桌面。Linux CI、KVM 与真机未运行。
- 两套全量验收后，新增 PCI 后端与完整记录比对。用两套实测日志重放并拒绝缺项和错误模式。
  `pci-trace.log` 再跑 Release 两种 PCI 访问及默认普通启动。两种访问均为 35 个功能、63 条 BAR，
  逐行一致。QMP 对 Dev 覆盖 63 条，Release 覆盖 62 条。后者在查询时未给出额外 AHCI
  控制器 `0000:00:06.0` 的 BAR4 正地址，不能据此声称所有条目经 QMP 独立验证。
- 接续 virtio 传输、virtio-blk 和 AHCI，需支持 16 位原子访问、线程栅栏和结构数组整体零初始化。

## 2026-12-31 自举覆盖三种块设备驱动

- 普通内核 48/72 个 C 目标及全部 7 个汇编目标由机内生成，清单 64 项。新增原版
  `virtio_pci.c`、`virtio_block.c` 和 `ahci.c`。支持 8/16 位整数原子操作、六种线程栅栏、
  结构数组和二维数组单零初始化。首轮计时测试发现 8 位按位或漏发 REX 前缀，
  已修正并确认两处均用 DIL。测试包含相邻字节、比较失败回写、符号扩展和回绕。
- 见 `build/verify/vgl-20261230/disk-dev2.log` 和 `disk-rel2.log`。Dev virtio-blk 和
  Release 双核 AHCI 各通过 162 个编译诊断和 29 次启动，含 23 轮 LLD 专项。
  独立构建和两套自举的 48 个 C 目标与 7 种测试变体逐字节一致，错换目标被拒绝。
  机内 79、128 输入的内核链接与 LLD 一致，512 文件归档、普通启动的 86 文件归档均核对。
- 两套均实测四核 ATA、双核 virtio-blk 和 AHCI。后两者各记录到 109、19 次完成中断，
  另用 `INTSPIC.O` 与 `BLKTEST.O` 配合 CF8/CFC 轮询，完成中断数均为 0，CPU 掩码均为 1。
  五轮均验慢写、取消、82 处写入或刷盘中断和整盘字节。virtio-blk 和 AHCI 另验错误恢复。
  Release 进程专项用 WHPX，两轮均收到 #XM、#GP。Dev TCG 仍有上述已知告警。
  复测两种时钟的 COM1、PS/2 与 USB 桌面及中文 FAT32 文件。未跑 Linux CI、KVM 或真机。
- 接续机内编译 virtio-rng、virtio-net、e1000 与 NIC 服务。两张网卡的原始驱动使用
  对外可见的只读回调表，需在常量数据的实际偏移发出函数地址重定位。

## 2026-12-31 自举网卡服务和只读回调表

- 机内编译原版 virtio-rng、virtio-net、e1000 和 NIC 服务。普通内核 52/72 个 C 目标、
  全部 7 个汇编目标由机内生成，清单共 67 项。独立编译时支持只读结构内的同类型函数地址。
  C 与汇编共用按实际位置生成的 `.rela.rodata`，同一 C 目标可带 `.data`。两张网卡的六个回调
  分别从只读节偏移 56 和 24 开始。128 输入链接另加 `TABLE.O`，在偏移 24 和 72 核对外部与
  局部函数。两套均额外验证 30 个位置、符号、重叠、加数、节或初始内容错误会被拒绝。
- 见 `build/verify/vgl-20261230/net-seed1.log`、`net-stress1.log`、`net-dev1.log` 与
  `net-rel1.log`。独立构建与两套自举的 52 个普通 C 目标、7 个变体逐字节一致，错换被拒。
  Dev virtio-blk 和 Release 双核 AHCI 各 168 项编译诊断和 33 次启动，含 27 次 LLD 专项。
  四轮网络专项另加 `/bin/net_test`，通过本地隔离以太网对端检查四核 virtio-net 的 MSI-X、
  双核 e1000 轮询及两张网卡各自的 PIC 与 CF8/CFC 启动。均核对随机源短读、DHCP 重获、
  DNS、UDP、TCP 双向传输和重传、文件请求响应、权限及 DMA 回收。
  另验五轮磁盘、两种时钟下的 COM1、PS/2 与 USB 桌面。Release WHPX 两轮 #XM、#GP 严格通过，
  Dev TCG 仍有两项已知告警。Linux CI、KVM 和真机未运行。
- 接续 HDA 和音频服务。混音器参数采用指向定长数组的指针，限幅依赖 16 位有符号上下界。

## 2026-12-31 自举 HDA 与并发混音

- 机内编译原版 HDA 与音频服务，普通内核覆盖 54/72 个 C 目标、全部 7 个汇编目标，
  清单 70 项。支持指向定长行的指针，核对步长、参数兼容性与左右声道隔离。
  增加 16 位有符号上下界和 1 至 12 个具名参数的同一行宏，检查转发、换序、
  参数缺失与重复。测试清单按剩余名额分配多级隐式目录，同时测满 512 个文件、
  256 个目录与 126 字节路径，运行时限额不变。
- `build/verify/vgl-20261230/audio-seed2.log`、`audio-stress1.log`、`audio-dev2.log`
  与 `audio-rel2.log`。独立构建与两套自举的 54 个普通 C 目标、8 个变体逐字节一致，
  错换被拒。Dev virtio-blk、Release 双核 AHCI 各 180 项编译诊断和 35 次启动，
  含 29 次 LLD 专项。两次 HDA 专项各加 `AUDTEST.O`、`/bin/audio_test` 和 WAV 测试数据。
  每轮均有 50 个并发混音周期，四核 MSI 完成中断分别为 106 和 105，PIC 与 CF8/CFC 轮询均为零。
  文件后端独立复查四份输出，限幅、增益、24 kHz 单声道和 44.1 kHz 双声道依次命中
  50507、753、6146 和 4800 帧。继续核对两种 PCI 访问、五种磁盘、四种网络、
  两种时钟下的 COM1、PS/2 与 USB 桌面。Release WHPX 两轮 #XM、#GP 严格通过，
  Dev TCG 仍有两项已知告警。Linux CI、KVM 和真机未运行。
- 接续 xHCI、USB HID、输入服务与键盘布局。

## 2026-12-31 自举 xHCI、USB HID 和键盘布局

- 机内直接编译原版 xHCI、USB 输入服务、HID 和通用键盘布局，普通内核覆盖 58/72 个 C 目标、
  7/7 个汇编目标，清单 71 项。剩余 14 个宿主 C 目标为入口与 Limine、四份文件系统源码、
  五份进程与系统调用相关源码、显示服务、virtio-gpu 和 VirGL。
- 用 Clang 关闭优化并逐表提取 9 张只读表。按机内布局比对 4620 字节，同时检查键位空洞、
  文件内符号、节内偏移、xHCI 中断计数和传输环屏障。独立构建与两套自举的 58 个普通 C 目标、
  8 个变体逐字节一致。每套额外修改表内 13 个位置和错换目标，均被拒绝。
- `build/verify/vgl-20261230/usb-probe1.log`、`usb-seed1.log`、`usb-stress1.log`、
  `usb-dev1.log` 与 `usb-rel1.log`。Dev virtio-blk 和 Release 双核 AHCI 各 180 项编译诊断、
  36 次启动，含 30 次 LLD 专项。两种 PCI 路径都验证 HID 键位溢出与重复、位打包坐标轴、
  描述符拒绝、传输环回绕、端点移除与重启。关闭 i8042 后，键盘和指针设备先后重接，
  检查键盘灯、拖动取消、恢复输入、拼音和中文 FAT32 读回。PIC 配合 CF8/CFC 使用相对鼠标，
  三次上线的中断数均为零。机内链接的普通内核使用绝对指针，MSI-X 计数依次为 22、48、69。
  均复核两种时钟的串口、PS/2 桌面、磁盘、网络与 HDA。Release WHPX 两轮 #XM 和 #GP 严格通过，
  Dev TCG 仍有两项已知告警。Linux CI、KVM 和真机未运行。
- 接续显示与 GPU。原版 VirGL 依赖宏续行、相邻字符串、函数内匿名枚举和静态断言，
  virtio-gpu 还使用嵌套结构内字符数组的字符串初值。

## 2026-12-31 自举显示服务、virtio-gpu 与 VirGL

- 机内编译普通内核的 61/72 个 C 目标和全部 7 个汇编目标，清单 72 项。
  剩余宿主对象为入口、Limine、四份文件系统和五份进程与系统调用源码。
  支持反斜杠续行、相邻字符串、块内枚举和静态断言、自动与静态字节数组的字符串初值。
  字符数组覆盖内嵌零、恰好放下正文、尾部填零、嵌套字段和对齐。
- 独立 SDK 构建与 Dev、Release 两次自举的 61 个普通 C 目标、8 个变体逐字节一致。
  从 Clang 分别提取 4 个着色器文本和 6 个索引，检查完整 700 字节和两字节对齐间隙。
  每套另对键盘、着色器和索引修改 25 个位置，错换普通和测试目标，均拒绝。
- `build/verify/vgl-20261230/gpu-strings1.log`、`gpu-seed1.log`、`gpu-stress2.log`、
  `gpu-stress3.log`、`gpu-dev1.log` 和 `gpu-rel1.log`。Dev virtio-blk 38 次启动，
  Release 双核 AHCI 开启 `--toolchain-virgl` 共 40 次。每套含 192 项编译诊断、31 轮
  LLD 专项、两种时钟下的 COM1、PS/2 和 USB 桌面、中文文件读回。二维显示在 PIC
  下首次显示与复位后中断数为 0/0，普通机内内核的 MSI-X 计数为 8/6。
  VirGL 窗口合成到 11 层，USB 轮在复位前后均通过深度遮挡，MSI-X 为 24/42。
  PS/2 轮断开渲染器后资源保持锁定，回退固件显示，关闭原窗口并重新打开终端计算。
- Windows ANGLE 两轮各输出两条已知 `texImage2D 0x00000501` 诊断。Dev TCG 的 DIVSD #XM
  与 LDMXCSR #GP 仍有已知告警。Release WHPX 进程测试两轮均严格通过。Linux Mesa CI、
  KVM 和真机未运行。
- 接续 FAT32 和 VFS。原始源码需要双 L 后缀、块内静态只读数组的默认清零、
  可写对象指针的绝对重定位，并保留文件系统和 Shell 各自的观测代码。

## 2026-12-31 自举 FAT32、事务日志与 VFS

- 机内直接编译原版 FAT 文件名、事务、FAT32 和 VFS。普通内核为 65/72 个 C 目标和 7/7 个
  汇编目标，清单 75 项。仅入口、Limine、IPC、进程、程序、请求、系统调用仍用宿主对象。
- 支持 LL/ll 和组合后缀、块内定长静态只读数组的默认清零、静态对象指针初值和
  `.rela.data`。检查串口指针从可写偏移 224 指向 32，128 项链接同时使用两种绝对重定位。
  核对空指针覆盖、未对齐、类型错误、TLS 与非法后缀。Clang 分别提取 210 条折叠记录和
  13 个长名槽位偏移，含中间的替换字符共 3377 字节。两套自举与独立构建的 65 个 C 目标
  和 10 个变体一致。每套另改 43 处只读数据和 12 处可写地址及目标，均被拒绝。
- `build/verify/vgl-20261230/fs-probe2.log`、`fs-negative1.log`、`fs-seed1.log`、
  `fs-stress1.log`、`fs-dev1.log`、`fs-rel1.log`。Dev virtio-blk 41 次启动，
  Release 双核 AHCI 含 VirGL 43 次。每套 205 项编译诊断、34 次 LLD 专项启动。
  两轮文件测试用同一专用盘，模拟多批次释放中断，重启后恢复 4 个扇区、释放剩余 14 个簇。
  宿主复查 29 个目录项、18 个簇和两份 FAT。文件和管道读写、归档读取 CPU 掩码均为 3。
  另验五轮块设备各 82 个写入及刷盘中断点。普通内核串口、键鼠、中文读回和图形均通过。
  Windows ANGLE 两轮各两条既有诊断，Dev TCG 两项异常告警仍在，WHPX 严格检查通过。
  Linux CI、KVM 和真机未运行。
- 接续进程、IPC、请求、系统调用和程序管理。程序参数复制的两条失败路径均跳到统一回收点。
  保留网络、音频、Files 与 Shell 的对象回收检查及各自测试宏。

## 2026-12-31 自举进程、程序、IPC、请求和系统调用

- 机内直接编译原版 `process.c`、`program.c`、`ipc.c`、`request.c` 和 `syscall.c`。
  普通内核 70/72 个 C 目标和 7/7 个汇编目标由机内构建。清单 78 项，宿主归档只剩
  `main.c` 和 `limine_boot.c`。保留专项内核的测试代码、宏和配套用户程序。
- 支持函数内标号和双向 `goto`，未定义标号定位到引用位置。实测 4096 条跳转成功，4097 条拒绝。
  程序启动时过长字符串和无效地址共用清理路径。独立 C 编译可多次传 `-D SYMBOL`，
  在网络、音频、文件和 Shell 测试中同时启用专用宏与对象回收检查。
- `build/verify/vgl-20261230/core-probe2.log`、`core-negative2.log`、`core-seed1.log`、
  `core-stress3.log`、`core-dev1.log`、`core-rel1.log`。两套的 70 份普通 C 目标和
  17 个专项变体均与独立构建一致。用普通目标替换任一变体、篡改 43 处只读常量、
  12 处可写地址或其目标均被拒绝。两套均检查 212 个编译错误、常规和 128 个输入的
  LLD 对照，512 个文件及 256 个目录的启动归档重建，38 次 LLD 专项启动。
- Dev virtio-blk 45 次，Release 双核 AHCI 含 VirGL 47 次。APIC 邮箱八核掩码 255，
  PIC 去掉 HPET 后使用 TSC，掩码 1，两次均验证八个阻塞发送者和接收端退出。
  软件包专用盘在版本切换时中断，重启恢复 2 个扇区，检查历史、回滚、私有运行库与两份 FAT。
  键鼠、中文读回、二维显示、VirGL 复位及失效回退均通过。Dev TCG 仍有两项 SIMD 异常告警，
  Release WHPX 两轮均收到 DIVSD #XM 和 LDMXCSR #GP。Windows ANGLE 两次各两条既有诊断。
  Linux CI、KVM 和真机未运行。
- 接续内核入口和 Limine 适配，继续保留普通启动及所有专项宏。`main-probe1.log` 定位到
  块内可写静态对象和 limine.h 条件编译。`main-probe2.log` 用临时编译器试编入口，
  尚需正式接入、对照和启动验收。

## 2026-12-31 自举原版内核入口及专项配置

- 直接编译原版 `main.c`，普通内核达到 71/72 个 C 和 7/7 个汇编目标。监测 CMake 实际入口宏，
  同时生成 17 个专项入口和原有 17 个生产单元变体。普通启动使用机内链接的内核，
  专项继续由 LLD 配入 CMake 测试代码。宿主归档只剩 Limine 适配。
- 支持块作用域静态存储、同名遮蔽、常量初始化与静态地址，以及无操作数的 `int3`。
  检查 7424 字节启动信息的私有符号、静态变量跨调用及递归存续、诊断文本与调用依赖。
  128 路径及 128 归档展开成员分开验收。两个上限之外的第 129 项均判错。
- `build/verify/vgl-20261230/main-probe2.log`、`main-tests1.log`、`main-dev2.log`、`main-rel2.log`。
  首次布局检查未更新静态对象大小，修正后两套均通过。对照 Clang 预处理输出及独立生成的 71 个普通 C 目标，
  用普通目标替换任一专项变体、改动断点、启动信息长度或标记与字符串时均拒绝。两套均通过 220 组编译诊断、
  普通及满容量 LLD 对照、512 个文件和 256 个目录的归档复建及 38 次专项启动。
- Dev virtio-blk 共 45 次启动，42 次 PIT、1 次 LAPIC。Release 双核 AHCI 共 47 次启动，
  10 次 PIT、35 次 LAPIC。两套各有两次在调度前检查异常。断点走 IST4，
  线程保护页故障为内核写入未映射页。COM1、PS/2、USB、中文文件、二维显示均通过，
  Release 另验 VirGL 复位与失效回退。Dev TCG 仍有两项 SIMD 异常告警，
  Release WHPX 两轮均收到 DIVSD #XM 和 LDMXCSR #GP。Windows ANGLE 两次各两条已知诊断。
  Linux CI、KVM 和真机未运行。
- 下一项为移除最后的宿主 C 目标。临时镜像 `lm-probe3.log` 已编译原版 `limine_boot.c`，
  三个请求段同 Clang 一致，尚需接入普通 SDK、对照完整链接和实际启动。

## 2026-12-31 普通内核全部目标机内重建

- `kernel.sh` 直接使用原版 `limine_boot.c`、第三方 `limine.h` 和其余生产源码，
  覆盖普通配置的 72/72 个 C 和 7/7 个汇编目标。按 CMake 的实际顺序链接，
  不再装入宿主内核目标或归档。单独用机内生成的描述符、上下文切换目标构造双成员
  归档，链接结果与直接输入相同。专项测试的附加代码仍由宿主构建。
- 增加 x86-64 预定义宏、条件预处理跳过非活动组、函数指针的原子读写、已用命名可写段。
  对照 Clang 核对 32、432、16 字节的三个 Limine 请求段与 11 个对象，检查发布 AP 入口
  前写入参数、回调调用和清空，拒绝损坏的标记、偏移、权限及指令。
- 证据见 `build/verify/vgl-20261230/lm-probe3.log`、`lm-dev1.log`、`lm-rel1.log`。
  两套全部 72 个普通 C 目标与独立重编结果相同，34 个专项变体均拒绝以普通目标替代。
  两套均通过 243 组编译诊断、16 个命名段上限与越界拒绝、128 输入链接、LLD 逐段对照、
  满容量 512 文件和 256 目录归档、38 次专项启动。普通启动直接使用机内内核与启动归档。
- Dev virtio-blk 45 次启动，42 次 PIT、1 次 LAPIC。Release 双核 AHCI 47 次启动，
  10 次 PIT、35 次 LAPIC。各有两次在调度前检查异常。串口、PS/2、USB 热插拔、拼音和
  中文文件、二维显示均通过，Release 另验 VirGL 复位和失效回退。Dev TCG 的两条 SIMD
  告警仍在，Release WHPX 两轮均收到 DIVSD #XM 和 LDMXCSR #GP。Windows ANGLE
  两次各两条已知诊断。Linux CI、KVM、真机未运行。
- 下一步接入更多系统程序，再推进完整启动介质重建。临时镜像 `us-probe2.log` 和
  `us-run2.log` 已试编 17 个程序并测试目录操作、管道与 Shell 重启。初代编译器、
  部分用户程序、测试代码和启动介质仍由宿主提供，完整系统自举未完成。

## 2026-12-31 自举 init、文件工具、播放器等 20 个系统程序

- `run --kernel-sdk` 或 `image --kernel-sdk` 增加 `/share/sdk/user.sh` 和 `user.map`。
  在无冲突的数据盘上运行 `sh -e < /share/sdk/user.sh`，然后
  `mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map`。
  用户态和内核脚本输出可以共存。默认清单排除可选的源码、脚本和私有头。
- 普通归档替换 `cc sh mkinit init cat echo ls pwd upper wc abi cpu lspci sleep mkdir rmdir rm mv cp play`。
  另外从同一源码编译网络、音频、文件、Shell 和包管理专项 `init`，逐轮检查 CMake 配置、
  调用依赖和入口路径。独立还原静态 ELF 的 PC32、PLT32、TPOFF32、完整指令、数据、填充与权限，
  再用 LLD 解析并链接同一批目标。每轮超时增至 600 秒。
- `mkinit` 保留默认和直接参数方式，新增清单名与绝对路径交替的替换表。20 组原错误用例、
  20 份错误替换表与混用参数均拒绝。中文含空格路径及 CRLF、LF、末行无换行通过。
  验收恰好 64 KiB、512 对替换，另查 512 个文件与 256 个目录的整个 SDK 归档还原。
- `build/verify/vgl-20261230/us-map1.log`、`us-dev1.log`、`us-rel1.log`。
  两套 25 份目标和 25 份 ELF 均与临时镜像中独立重建的结果逐字节相同。
  分别拒绝 275 份单字节改动的映像和五种错配的 `init`。COM1 检查中文目录的复制、
  重名保护、移动、读回和删除。普通归档分别为 6828444 和 6172324 字节。
- Dev virtio-blk 45 次启动，Release 双核 AHCI 47 次启动。各含 38 次专项启动，
  普通启动验收无 HPET 和有 HPET 的串口、PS/2、USB、二维 GPU，Release 加 VirGL 复位与失效。
  Dev TCG 两条 SIMD 告警仍在，Release WHPX 两次均收到 DIVSD #XM、LDMXCSR #GP。
  WHPX 性能监控及向量 0 提示、Windows ANGLE 两次各两条已知诊断仍在。未跑 Linux CI、KVM 或真机。
- 下步接入网络服务、网络命令与 Counter。`more-probe1.log`、`nd-probe1.log`、`nd-run1.log`
  已用临时镜像验证补充 32 位整数边界后可编译并链接，两个虚拟网卡的本机 TCP 及桌面操作通过。
  尚需正式接入 SDK、设备专项回归和普通启动，继续保留其他用户程序及完整介质重建。

## 2026-12-31 机内构建 netd、net 与 Counter

- 沿用 `run --kernel-sdk`、`sh -e < /share/sdk/user.sh` 和
  `mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map`。
  静态程序由 20 个增至 23 个。新增网络服务及 IPv4、DHCP、TCP、流处理，
  网络命令及 DNS 客户端，还有使用主题、剪贴板和 UTF-8 的 Counter。
  内核与用户态各自编译的 UTF-8 目标须相同。
- 首轮在 `timing.c` 的 `(uint32_t)INT32_MIN` 断言处失败。保留原断言，给机内编译器
  补齐 32 位有符号整数上下限和整型常量转换，按目标位宽截断、扩展后再提升。
  新增静态断言、运行时读回和 8 个错误用例，共验收 251 个编译诊断。
  独立检查网络句柄上限、TCP 序号回绕、初始 UDP 端口 49152 和三处 PC32 引用。
- 第二轮复核时发现网络专项 `init` 需要可响应 `STOP` 的服务，主动停止两套旧测试。
  现由 `utests.sh` 另编译 `tnetd.o`，只在四轮网络专项替换普通服务。
  核对 CMake 定义、入口、字面量与调用，普通版不能有该退出分支。
  5 种专项 `init` 和 1 种专项 `netd` 均独立链接，不进入普通归档。
- 第三轮 Release 通过。Dev 的音频采样通过，但 `aid` 的通知插入了 `echo` 分次写出的
  启动消息，完整串口断言失败，见 `nd-dev3-audio-interleaving.log`。保留原断言。
  `echo` 改为短行一次写出，超出 1024 字节按参数分批。新增空参数、恰好填满及跨界检查。
  应用包与放入普通归档的静态版均实测，见 `echo-test2.log`。最终两套回归中，
  除各 3 次预期异常启动外，其余共 90 次均出现完整的启动消息。
- 日志位于 `build/verify/vgl-20261230/`，独立测试另见 `cast-test1.log`、`tnetd-test1.log`。
  完整复跑见 `nd-dev4.log`、`nd-rel4.log`。两套配置的 29 份目标和 29 份 ELF
  均与独立镜像重建的结果逐字节相同。各拒绝 319 份单字节变更、5 种错配的 `init`
  和两种互换的 `netd`，另查网络常量及端口初值的 5 处错误。普通归档各含 86 个文件，
  Dev 和 Release 分别为 6803356 和 6246084 字节。
- Dev virtio-blk 47 次启动，Release 双核 AHCI 49 次启动。两者各含 38 次专项启动，
  覆盖两种网卡、PCI 两种访问方式、DNS、UDP、TCP 重传、半关闭、FAT32 和 DMA 回收。
  普通启动分别接入受限的 virtio-net 与 e1000，从宿主回环地址向机内服务发起连接，
  验证 DHCP、请求与响应、半关闭、管道和文件读回。见各构建目录下的
  `toolchain-serial-virtio-boot.log`、`toolchain-serial-e1000-boot.log`。
  核对 PS/2、USB、Counter、拼音、中文路径和 GPU 复位，Release 另测 VirGL 复位与失效。
- 两组 HDA 录音的限幅、增益和重采样均通过。Dev TCG 仍报告 DIVSD 和 LDMXCSR 异常未送达，
  Release WHPX 两次均收到 #XM、#GP。WHPX 性能监控和向量 0 提示、Windows ANGLE
  的 4 条已知诊断仍在。未运行 Linux CI、KVM 或真机。
- 用户要求为其他项目保留额度，本阶段提交后暂停持续目标。恢复时先接终端及其依赖。
  `more-probe1.log` 中 `terminal.c` 可单独编译，但 `user/graphics/bidi.c`
  的块内 `struct status` 声明仍失败。先补局部标签作用域、遮蔽和恢复，检查静态链接的
  参数容量，分别验收普通终端与 `SCENEOS_PROGRAM_SELF_TEST` 版。其余用户程序、
  初代工具链、部分测试代码和外层启动介质仍依赖宿主，后续范围按原路线图保留。

## 2027-01-01 M5.5 窗口切换与焦点

- 普通启动按最近使用顺序 Alt+Tab，F7 或 Ctrl+Alt+Tab 保持预览，Esc 取消。
  预览按进程识别实例，保留 F6。Ctrl+Esc 打开开始菜单，Tab 交给应用。
  设置和计算器支持控件导航，任务栏支持最小化和恢复。标题栏按钮支持悬停、按下和移出取消。
- Dev 通过 `--desktop`、`--windows`、`--programs` 和 `--virgl --windows --usb`。
  Release 通过 USB 桌面、窗口、设置、剪贴板、拖放、码点和文件管理。修正旧测试中
  /share/compiler 和 /share/sdk/boot.list 导致的目录位置变化。已审查四窗口切换截图。

## 2027-01-01 M5.5 轮廓字形

- 用 SOF1 轮廓和用户态灰度光栅器替换 5×7 字形。普通构建离线校验
  22348 个轮廓及随附许可，保留位图、字宽、输入法和连写。审查普通启动的
  `desktop-pinyin.png` 和四窗口 `desktop-alt-tab.png`，尚未完成原生 DPI 绘制。
- Dev 通过普通桌面、程序、virtio-gpu 桌面、VirGL 窗口与设置、文件系统回归。
  Release 通过 PIC 桌面、USB、窗口、程序、设置、词组、码点、双向、剪贴板、拖放、
  文件管理、自动化和 VirGL 失效回退。修正归档顺序的断言，新增轮廓目录及只读检查。
  Dev `--toolchain --virtio-disk` 已用新归档复验原有能力，匹配 88 个文件、
  11726704 字节，未扩展自举覆盖。未运行远程 CI 和真机。

## 2027-01-01 M5.5 物理分辨率

- `.\run.ps1 --resolution 1600x900 --usb`，默认仍为 1024×768。QEMU VGA 在 1366 下
  只输出 1360 列，这一档自动选择 virtio-gpu 2D，不能与 VirGL 同用。
  1600×900 和 1920×1080 已通过固件和 VirGL 路径，1920×1080 另验四核 2D。
- `smoke --display-mode --resolution 1366x768 --usb` 校验 QEMU 画面尺寸、混排、
  指针裁剪、右侧按钮与底部菜单。已审查多档截图，保留完整 1024×768 基线，
  复验 USB + 2D 桌面及 VirGL 窗口复位。尚未验证真机、ISO 和远程 CI。

## 2027-01-01 M5.5 原生 DPI

- 100%、125%、150% 在物理像素上绘制字形、控件、客户区、窗口图层和指针。
  切换时先分配所有新客户区，分别迁移已提交和暂存画面。旧客户端保留最近邻迁移结果，
  主题客户端从自身数据重绘。已验证分配中途失败保留原画面并能重试。
- 普通启动四档分辨率均验证中英文字形灰度和相邻物理像素的按钮命中，
  覆盖 PS/2、USB、固件、四核 2D 与 VirGL。复验基础桌面、程序、拖放、双向文本、
  八窗口、设置跨启动和渲染器丢失。检查了 1366×768、1920×1080 与设置截图。
  Windows VirGL 仍偶见两条 ANGLE texImage2D 0x00000501 诊断，画面断言通过。
- 首轮工具链回归期间修改了 output.c，调试行表差 32 字节。冻结源码后复跑
  `smoke --toolchain --virtio-disk`，机内归档 88 文件共 11,741,936 字节逐字节匹配，
  TSC/HPET、COM1、TCP、PS/2、USB、virtio-gpu 启动通过。远程 CI 未运行。

## 2027-01-02 M5.5 窗口尺寸与终端

- 首个可变窗口为终端。双击标题栏、最大化/还原按钮、从最大化拖出、四边四角、
  右键标题栏或 Alt+空格的窗口菜单（M/S/N/X/R/C）和键盘移动/调整大小均可用。
  其他四个应用保持固定尺寸。保留 124 字节窗口包，参见中英文窗口 API。
- 终端从初始 48×17 自适应，最多保留 16,384 个字素簇和硬换行，滚轮与翻页回看。
  上下键浏览当前终端 32 条非空命令并恢复草稿、光标与选区。大窗口按需释放
  壁纸和合成缓存，原 32 MiB 匿名映射预算不变。多个大窗口仍可能无法同时扩展。
- `smoke --resize` 在默认 PS/2、USB、1366×768 2D、1600×900 VirGL 和全高清 USB
  通过，覆盖实际命令重排、菜单、恢复、滚动、历史和 125% 最大化切换。审查了菜单与
  最大化截图。调整了测试的高度，避免把 20 行窗口当作 21 行及误认未重绘的过渡帧。
  复验基础桌面、双向文本、剪贴板、拖放、设置重启、1366 三档缩放、VirGL 程序、
  八窗口复位和渲染器丢失。保留既有 Windows ANGLE 诊断。远程 CI 未运行。

## 2027-01-02 M5.5 终端选区和上下文菜单

- 可在输入行点击定位、拖选替换，回看中可拖选输出。双击按字符类别扩展，三击按行。
  右键或 Shift+F10 打开复制、粘贴和全选输入菜单。Ctrl+C 有选区时复制，
  无选区时清行并保留剪贴板。跨行复制将硬换行替换为空格，软换行直接拼接，
  超过 4095 字节整次拒绝。保留 Ctrl+Shift+C、Ctrl+Insert、Ctrl+V 和 Shift+Insert。
- 选区按实际绘制的字素、方向与单元格定位。拖动绑定起始 PID，移动合并，松开时
  坐标裁剪到客户区。未实现拖到边缘自动滚屏。词选择为字符分类，尚无中文分词。
- 普通 `--clipboard` 通过 PS/2、USB、VirGL 与 PIC+TSC，`--bidi` 覆盖阿拉伯文鼠标复制。
  另验全高清调整窗口、基础桌面、设置重启和 VirGL 程序专项。已看中文反向选区截图，
  两条既有 Windows ANGLE 诊断仍在。同步了 CI，远程未运行。

### 终端独立字号

- Ctrl 加等号、加号、减号或滚轮调到 14 至 28 逻辑像素，Ctrl+0 恢复 16。
  按客户区内的实际边界换算字号与 DPI。字体度量、重排、选区、光标和命中共用同一套数据。
  仅终端登记缩放，字号按窗口保存，关闭后不保留。桌面和其他应用仍沿用系统缩放。
- 四档分辨率的普通 `--display-mode` 均通过，含 USB、VirGL、125% 与 150%。
  人工查看了 1024×768、150%、18 像素字号的截图。USB `--bidi` 覆盖阿拉伯文连字
  和选区复位，另验 `--clipboard --usb` 与 `--programs --virgl`。未执行远程 CI。

### Windows 常用操作与窗口排列

- 左右 Win 键、菜单键由 PS/2 和 USB 解码。Win 单按松开切换开始菜单，Win+Tab 保留预览，
  Win+E 文件，Win+I 设置，Win+空格切布局，Win+数字按任务栏位置激活或最小化。
  Shift 单击任务或 Win+Shift+数字开新实例。设置仍为单例。
- Win+D 和右下角窄条切换显示桌面，保留原堆叠和之前最小化的窗口。
  任务栏、开始菜单和标题栏均支持按下后移出取消。终端用方向键配合 Win 排列，
  或拖标题至屏幕侧边贴靠、顶部最大化。连续排列后可返回原始大小。窄屏优先最小宽度。
- 本地通过 `--keyboard`、`--windows`（PS/2、USB、VirGL USB 和 VirGL 设备丢失）、
  `--resize`（1024×768 PS/2、1920×1080 USB）、`--display-mode`（1366×768 USB）、
  `--desktop --usb`、`--programs --virgl`。人工核对了 1024×768 左贴边截图。
  对照新增的 HID 用途和键码更新了原有只读表长度、偏移的逐项验证，未增加自举范围。

## M5.5 应用按钮与输入反馈

- 计数器、计算器、设置已共用 `buttons.h`，按下跟随指针，松开时仍命中原按钮才执行。
  Tab 与 Shift+Tab 切换焦点，空格或回车激活。桌面按 PID 捕获，失焦、输入丢失、
  缩放或键盘操作均可取消。显式注册 `WINDOW_CONTROLS`，原点击、选择和拖放协议保留。
- 本地通过 Dev `--desktop --usb`、`--programs --virgl`，Release `--windows --virgl --usb`、
  `--display-mode --resolution 1920x1080 --usb`、`--settings`、`--clipboard`、
  `--drag-drop`。核对了 `desktop-controls.png` 中按住计算器数字键的状态。
- 在 `3f98657` 的完整 `--toolchain --virtio-disk --timeout 750` 回归中，机内链接的内核
  与 88 项启动归档通过 TSC、HPET、COM1、TCP、PS/2、USB 与 virtio-gpu 启动测试。
  新控件提交另在隔离测试盘用机内编译器和静态链接器构建计数器，再用该 ELF 通过
  普通 Dev `--windows`。未在控件改动后重复完整自举，未扩展自举范围。

## M5.5 文件管理器导航与按钮

- `WINDOW_ITEM_VIEW` 让 Files 在提交画面时发布可拖动列表范围。列表内单击选择、双击打开，
  拖放仍校验来源与卷版本。其余区域使用统一按钮捕获。Tab 跳过不可用的历史按钮。
  空格可激活聚焦按钮，回车不能确认删除和传输。列表 Ctrl+C 复制，名称框清空时保留剪贴板。
- 每个进程保留 16 个目录位置，重新访问会按实时文件系统版本检查，路径失效仍在原目录。
  支持 Alt+左/右、前进后退按钮、鼠标侧键、Alt+上、Alt+Enter、Ctrl+Shift+N。
  文件列表次要文字从 8 提到 14 逻辑像素，详情保留精确字节数。
- Dev PS/2、Release USB AHCI 的 `--file-manager` 通过，含失效历史、按下移出、
  双击、删除保护、Unicode 改名、复制取消和宿主读取两份 FAT。人工检查了
  `desktop-navigation.png`。另通过 `--drag-drop`、`--clipboard`（PS/2、USB）、
  `--bidi`、`--programs --virgl`。普通文件管理回归增加操作，限时调至 120 秒。

## M5.5 地址栏与名称选区

- Files 的路径框支持单击、Ctrl+L、Alt+D 选中路径，回车访问绝对或相对目录、预览文件，
  不执行程序。定位文件用同一卷版本查索引、切父目录并打开，失败保留错误提示。
- 地址栏、改名和新建等输入框按字素拖选，支持 Ctrl+A、Shift+方向键或 Home/End、复制、
  粘贴替换、删除选区。F2 预选文件主名，原测试需要在末尾输入时显式按 End。
  终端与 Files 共用视觉半格到逻辑位置映射。拖动超过可见文本的连续自动滚动仍待完善。
- Dev `--file-manager` 实测跨目录输入、拖选、选区复制、保留 .TXT 后缀，核对了
  `desktop-address.png`。另通过 `--files --virtio-disk`、`--clipboard`、`--drag-drop`、
  `--display-mode --resolution 1366x768 --usb`，Release USB 的 `--phrases`、
  `--codepoints`、`--bidi` 和 AHCI 文件管理路径。未扩展自举。

## M5.5 文件右键与键盘菜单

- 共用桌面弹出菜单。Files 按帧提交可见列表、选中行和编辑框范围。右击先选中目标行，
  按菜单键或 Shift+F10 也可访问。行、列表空白和文本框各有可用命令。只读目录禁用修改，
  无文件剪贴板时禁用目录粘贴。删除和粘贴仍经确认，用户态协议消息仍是 124 字节。
- 解决两个真实输入问题。文字菜单加宽避免 Select all 和快捷键重叠。比较指针实际坐标，
  USB 数位板原地松开右键保留首项焦点。已核对 `desktop-file-menu.png`。
- 通过 Dev 双核 LAPIC 与 USB 相对鼠标 virtio 盘、Release USB 数位板 AHCI 与 PS/2 virtio 盘
  `--file-manager`。另通过 `--programs`、`--resize`（含 1920×1080 USB）、
  `--windows --virgl --usb`、USB 拖放、USB 和 PIC/TSC 剪贴板、`--desktop --usb`。
  包含真实鼠标、Shift+F10、F2、Alt+Enter 和点击外部取消。实体菜单键仍取决于宿主转发。

## M5.5 桌面图标与布局

- `user/desktop/icons.c` 给桌面、开始菜单、任务栏、标题栏和切换器提供同源图标。
  `shortcuts.c` 管选择、双击、拖动换位、键盘、按输出尺寸重排和显式保存。
  图标进入背景缓存，移动预览用既有面板，右键与 Shift+F10 复用系统菜单。
- `ICONS.CFG` 和 `SCENE.CFG` 各自校验，复用版本核对和定长写入。布局只在
  Save layout 时保存，文件内容有变化就拒绝。当前五个快捷方式只对应内置程序。
- `--shortcuts` 已覆盖四档分辨率、三档缩放、PS/2、USB 平板、virtio-gpu、VirGL 和
  两次启动，验证真盘字节、双 FAT、冲突保护和截图。另通过 `--desktop`、USB
  `--windows`、`--settings`、`--resize`、`--file-manager` 和 VirGL `--programs`。
  Windows 宿主 ANGLE 在 VirGL 下仍打印 `texImage2D 0x501`，本轮截图、合成和回读检查通过。

## M5.5 开始菜单与任务栏

- `start.c` 支持输入筛选、别名、光标定位、全选、清除和空结果。Win+S 直接打开搜索。
  当前目录为内置应用，搜索框只收 19 个可打印 ASCII 字符。未实现全盘搜索。
- `launcher.c` 的 Win+T 和悬停预览复用 Alt+Tab 缩略图，只读取已提交的客户区。
  支持激活、关闭、移出取消、中键新开、Shift+F10、任务右键与 Win+X。F1、F8
  及开始菜单提示放大到 14 逻辑像素。任务操作重验 PID。
- `--launcher` 通过 Dev PS/2、Release USB 平板 PIC 和 VirGL，含后台最小化和关闭、
  预览移出取消、双实例、150% 搜索点击。已审查截图。另通过双核和 VirGL
  `--windows`、USB 平板 `--desktop`、1366×768 virtio-gpu `--shortcuts`、
  `--settings`、1920×1080 `--display-mode`。Windows 宿主仍可能打印前述 ANGLE 报错。

## M5.5 文件列表滚动

- `browser/list.c` 分离第一条可见索引与整个目录的选择。普通滚轮每格三行。
  `scrollbar.h` 用通用控件捕获，拖动、取消、轨道翻页均不改选择。Home 和 End
  走全目录。菜单能找回屏外选择。只读和空目录按钮会禁用并跳过 Tab 焦点。
- `--file-manager` 通过 Dev PS/2、双核 LAPIC、Release USB 平板和 USB AHCI，
  核对了 QEMU 截图、卷版本冲突、原选中项、测试盘与双 FAT。增加滚动场景后 Dev
  实测约 110 秒，默认限时改为 150 秒。另通过 `--files`、`--clipboard`、
  `--drag-drop`、`--bidi` 和 `--programs`。仍按单项操作，未覆盖大目录性能极限。

## M5.5 设置与关闭确认

- `WINDOW_DOCUMENT` 选择接收有序关闭请求和 Ctrl+S，老窗口沿用 CLOSE。新增
  `dialog.h`，设置按选项比较本次草稿与已应用值。外部布局和拼音切换保留编辑。
  关闭时默认取消，保存收到成功响应再退出，写入冲突时保留已应用值和窗口。
- `--settings` 通过双核 LAPIC、Release USB 平板、PIC/TSC、Dev VirGL USB 平板。
  复核确认框和夜间高 DPI 的 QEMU 截图、两次启动与双 FAT。另验 `--windows`、
  `--launcher`、`--programs`。配置格式和原消息长度未变。

## 建议下一步

本次按用户要求在设置阶段后暂停。最后用 Dev 普通 `--desktop` 验证键鼠、命令执行、
中文路径重定向和 FAT32 回读。Windows 宿主 VirGL 回归中仍有 ANGLE 的
`texImage2D 0x00000501` 报错，客户机合成、读回和恢复验证通过，原因待查。

恢复后接续 M5.5 P2。系统监视器仅调研，尚未修改内核或 ABI。候选实现如下。

- `kernel/src/core/process.c` 管理进程列表，`thread.c` 和 `parallel.c` 分别调度 BSP
  和 AP。统计运行时间须覆盖两种调度和迁移，不能把调度次数换算为 CPU 百分比。
  可在 `arch/x86_64/paging.c` 成功映射、解除映射时记私有页数，全局空闲页已有
  `scene_physical_free_pages()`。区分进程映射和系统总用量。
- 如增加只读快照，遵循兼容性政策追加调用号并验证权限和布局。限制可见字段，
  避免暴露参数、地址或其他敏感数据。用普通启动验证启动和退出、负载、内存变化、
  暂停刷新、双核和旧程序。新增应用保留 ICONS.CFG 编号和原快捷键。
- 文本编辑器、图片查看器和统一视觉仍待实现。早期记录中的“继续机内构建”属于已暂停的旧计划。

每个阶段都应同步：实现、自动化 QEMU 验收、CI、中英文项目/开发/API 文档。
用户已授权在适当阶段执行 `git add .` 与 `git commit`，完成必要验收后可直接
提交阶段成果；不执行 push。按上述要求主动接续下一阶段。

## 安全与仓库注意事项

- `OSWork` 下还有 `nnos` 历史仓库。不要执行其中的环境部署脚本，尤其是：
  `nnos/tool/04Oneykey.bat`、`nnos/tool/03部署环境.bat`，它们会修改环境变量或
  复制工具到系统位置。
- 不要运行 NNOS 的旧构建/运行脚本，除非用户明确要求且先审阅副作用。
- NNOS 当前已有两个历史未提交编译产物，保持原状：

  ```text
   M src/nnos/nnos.img
   M src/tools/qemu/fdimage0.bin
  ```

- SceneOS 的 bootstrap 只允许把固定版本依赖放在项目内 `.scene-sdk/`，不得修改
  系统 PATH、注册表、shell profile 或全局工具目录。
- 自动部署环境脚本若未来需要测试，应让用户在隔离环境运行，不要直接在物理机
  执行高副作用安装逻辑。
- 构建产物位于 `build/`，不要提交。
- 修改文档时维持 `docs/zh` 与 `docs/en` 的结构和内容对等。

## 新会话接手检查清单

- [ ] 当前 cwd 是新路径 `E:\WORKSPACE\AgentWork\OSWork\SceneOS`。
- [ ] `git status --short` 已检查，未覆盖用户改动。
- [ ] HEAD 与本文记录核对；若更晚，以 Git 和现有文档为准。
- [ ] 已阅读路线图、架构、构建和输入文档。
- [ ] 未执行 NNOS 危险脚本，未修改其两个历史产物。
- [ ] 开始修改前先跑一次默认 Dev build/smoke 建立新路径基线。
- [ ] 完成后跑与风险相称的全部回归，更新中英文文档并仅在用户授权时 commit。
