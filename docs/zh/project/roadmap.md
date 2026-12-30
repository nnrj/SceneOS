# 实现路线图

路线图描述顺序，不承诺日期。每个里程碑必须有可自动验证的完成条件。

## M0：可复现启动骨架（已完成）

- C17 + NASM 的 x86-64 freestanding 工程。
- CMake Presets + Ninja。
- 固定版本 Limine，兼容 BIOS/UEFI 启动镜像。
- 串口日志、panic、boot info、内存映射摘要。
- framebuffer 启动场景；无 framebuffer 时继续 headless。
- Windows/Linux 包装脚本、工具诊断和项目本地 bootstrap。
- QEMU UEFI 虚拟 FAT 冒烟测试；Windows 无 ISO 工具也可运行。

## M1：异常与内存（初版完成）

- GDT、IDT、异常入口和寄存器现场。（已完成初版）
- 区域位图物理页分配、释放与复用。（已完成初版）
- SceneOS 自有 CR3、四级页表映射/取消映射与高半内核堆。（已完成初版）
- 页故障诊断、地址翻译和跨页堆测试。（已完成初版）
- TSS、Ring 0 栈与关键异常 IST。（已完成初版）
- 可拆分、合并、释放和复用的内核堆。（已完成初版）
- 单 BSP 抢占下的物理分配、映射和堆操作保护。（已完成初版）
- 回收动态中间页表，撤销所有私有根中的共享入口。（单 BSP 初版完成）
- 启动与运行期物理保留区、对齐连续页分配、整段释放、耗尽与恢复验收。（单 BSP 初版完成）
- 堆增长失败回滚、尾页归还与容量边界验收。（单 BSP 初版完成）
- 单页 slab 缓存、进程和文件对象接入、空页归还。（单 BSP 初版完成）
- 2–8 核并发堆、物理页和 slab 分配，跨核释放与共享映射失效。（xAPIC 初版完成）

## M2：时间、中断与输入（进行中）

- PIC 兼容启动、ACPI MADT 探测与 Local APIC/IOAPIC 迁移。（已完成初版）
- PIT 100 Hz 硬件 tick 与中断 watchdog。（已完成初版）
- 共享 ACPI 表查询、HPET 首选时钟、PIT 校准 TSC 回退、纳秒换算与启动期
  定时器队列。（已完成初版）
- 固定 legacy IRQ 注册表、MADT override 路由、注册/注销与 PIT 驱动迁移。
  （已完成初版）
- PS/2 Set 1 键盘输入与统一语义按键事件队列。（已完成初版）
- Pause、Print Screen、小键盘与运行时指示灯确认。（QEMU 初版完成）
- PS/2 三字节鼠标包与相对指针事件。（已完成初版）
- CPUID/TSC 频率交叉校验、诊断与边界自测。（已完成初版）
- BSP Local APIC timer 的 HPET/PIT 校准、单次/周期触发、停止和待处理中断
  清理；PIC 兼容回归。（已完成可选评估初版，默认仍使用 PIT）
- BSP 本地定时器驱动抢占与单次截止唤醒，停计后回退 PIT。（可选初版完成）
- 定时器按需扩容、稳定取消、失败回滚和回收，抢占下保持分派上限。（初版完成）
- 跨电源状态验证。ARAT 诊断与计数器停转注入已覆盖，
  仍需真机深度 C 状态和变频验收。
- 最小 US 键盘布局、Shift/Caps 规则、派生 Unicode 文本事件与 UTF-8 编码。
  （已完成初版，转换位于输入消费者侧）
- IntelliMouse 滚轮协商、三/四字节包、九位位移修复及 APIC/PIC 输入验收。
  （已完成初版）
- 输入 FIFO 压力扩容、部分失败回滚、溢出统计和空闲回收。（BSP 初版完成）
- Explorer 五键、双轴滚动、桌面路由与计数器画面验收。（初版完成）
- US、INTL、DE 和 AR 切换，AltGr、拉丁死键与 UTF-8 终端回显。（初版完成）
- 离线拼音、键鼠候选选择与多字符组合文本。（初版完成）
- BSP 内核输入独立订阅、过滤、慢读者隔离与阻塞唤醒。（初版完成）

## M3：线程、进程与用户态（单 BSP 初版完成）

- BSP 协作式内核线程、软件上下文切换、保护栈、退出和显式回收，以及寄存器/
  栈隔离/生命周期/保护页 QEMU 验收。（已完成初版）
- 原子条件检查与等待入队、FIFO 单个/批量唤醒、阻塞输入消费者与真实 IRQ 唤醒。
  （已完成初版）
- 单调截止时间、按线程 ID 取消等待、有时限的阻塞输入。（已完成初版）
- 工作线程休眠、独占 join、进程回收权隔离与用户态 sleep。（初版完成）
- 逐线程 x87、MMX、SSE2，抢占隔离、硬件异常验收与用户态 calc。（BSP 初版完成）
- 启动线程兼任空闲上下文，中断唤醒与限量定时器回调。（已完成初版）
- 逐线程可嵌套不可抢占区与调度入口检查。（已完成初版）
- 可选 PIT 时间片抢占、最外层退出时延迟切换及忙线程下的输入验收。（已完成初版）
- 低、普通、高三级加权轮转，保留启动线程与低优先级线程的运行机会。（已完成初版）
- 工作槽位从 8 个按需扩展到 32 个，回收空闲尾组，验证分配失败回滚。（已完成初版）
- 单 BSP 共享资源抢占审计，覆盖 IRQ、输入、日志、内存、计时及进程生命周期。（初版完成）
- x86-64 TSS RSP0 随线程切换及启动线程入口栈恢复。（已完成初版）
- 内置 Ring 3 程序、PIT 中断返回和四种受控页故障。（已完成专项验证初版）
- 私有低半区、内核高半区共享、线程切换页表、跨页复制与私有页表回收。（已完成初版）
- 单线程进程、用户态抢占、退出与等待、异常隔离、首批系统调用。（已完成初版）
- 有界邮箱 IPC、发送授权、截止时间和对端退出处理。（已完成初版）
- 静态 ELF64 用户程序、只读 initramfs、基础 libc 与普通启动父子程序。（已完成初版）
- 静态 TLS、FS/GS 现场、线程局部 errno、加载失败回滚和保护页。（初版完成）

## M4：存储与 Unix 命令行（初版完成）

- 同步块设备与 ATA PIO 验证驱动。（已完成初版，M6 接入 virtio 与 AHCI）
- VFS、FAT32 读写、文件描述符和路径语义。（初版完成）
- FAT32 子目录、文件和目录删除、元数据、引用保护、重启和盘面核验。（短名初版完成）
- 重命名与跨目录移动、独占暂存、用户态 cp 和 mv。（短名初版完成）
- 项目数据盘扇区回滚、重挂恢复和分批簇链回收。（QEMU 初版完成，真机掉电未验证）
- VFAT 长名、Unicode 路径、短别名、跨簇目录项恢复和中文键鼠验收。（初版完成）
- 交互式 COM1 救援控制台、启动参数与无显卡无 PS/2 回退。（QEMU 初版完成）
- 用户态 Shell、管道、重定向和基础 Unix 工具。（初版完成，屏幕终端在 M5）

## M5：一等桌面（初版完成）

- 用户态窗口服务器、32 位 ARGB 合成器和窗口协议。（初版完成）
- 屏幕与窗口像素缓冲按需映射和释放，使用进程私有保护页。（初版完成）
- 任务栏、终端、计数器、焦点、拖动、最小化、关闭和重启。（初版完成）
- 普通启动的键鼠、画面与进程回收验收。（`smoke --desktop`）
- 基本平面、补充平面点阵、离线拼音与 Unicode 码位输入。（初版完成，`smoke --codepoints`、`--desktop`）
- Unicode 16 扩展字素簇编辑与 NFC 显示。（初版完成，`--programs`、`--files`、`--codepoints`）
- 离线拼音词组、分音、混选和整词撤销。（初版完成，`--programs`、`--phrases`）
- Unicode 16 单行双向排序、阿拉伯语键盘和上下文整形、混排编辑。（定宽点阵初版完成，`--programs`、`--bidi`、`--text-input`）
- 通用窗口注册、Start、多实例层叠、计算器和输入丢失恢复。（初版完成，`smoke --windows`、`--programs` 和 `--thread-wait`）
- 目录版本、条件路径操作和暂存版本跟踪，防止误删同名新项或将副本发布到被替换的目录。（初版完成，`smoke --files`）
- Files 目录浏览、文字与二进制预览、创建、改名、文件复制、移动、删除和冲突保护。（初版完成，`smoke --file-manager`）
- 会话文本剪贴板、终端选区、跨窗口粘贴与中文长路径。（初版完成，`smoke --clipboard`、`--programs`）
- 文件拖放、跨窗口复制与移动确认、终端引号参数、剪贴板传递文件。（初版完成，`smoke --drag-drop`）
- 设置、分辨率适配的逻辑 DPI 缩放、日夜主题、输入偏好和重启恢复。（初版完成，`smoke --settings`）

## M6 以后

- ACPI 读区间与 MCFG 校验、PCI 启动枚举、ECAM 与 CF8/CFC、只读 `lspci`。（初版完成，[验收](../development/pci.md)）
- PCI 端点独占、MMIO、相干 DMA、单向量 MSI-X 和解绑。（初版完成，`--pci`、`--block --virtio-disk`）
- 现代 virtio-blk 数据盘、缓存刷新、错误处理、日志恢复和桌面操作。（初版完成，[验收](../development/pci.md)）
- MADT 处理器匹配、离线插槽与多 IOAPIC 路由。（[初版验收](../development/interrupts-and-time.md)，双控制器实机投递待验）
- 继续完善 ACPI、设备热插拔、IOMMU 和更多驱动。
- [跨核单调时间](../development/interrupts-and-time.md)、启动 TSC 偏差测量和校正。（初版完成，长期漂移待验）
- SMP [内核线程调度、抢占、迁移和负载均衡](../development/kernel-threads.md)。（AP 初版完成）
- BSP/AP 混合 FIFO、远端唤醒与取消、休眠和截止时间。（初版完成，`--smp`）
- [用户态抢占迁移、亲和性继承与跨核异常回收](../development/kernel-threads.md)。（初版完成，`--process --cpus 4`、`--shell --cpus 2`）
- 跨核邮箱、权限撤销、八发送者竞争与退出回收。（初版完成，`--ipc --cpus 8`）
- [跨核同步服务请求、授权、超时与回收](../api/process.md)。（初版完成，`--shell --cpus 8`）
- 跨核管道与只读归档共享偏移。（初版完成，`--shell --cpus 8`）
- [跨核块请求与 FAT32 共享文件](../api/storage.md)。（初版完成，`--block --slow-disk`、`--files --cpus 8`）
- FAT32 顺序读写复用已校验的簇位置，保留双 FAT 检查与事务回滚。（`--block`、`--toolchain`）
- 持续审计共享服务并发。进程生命周期、路径管理和控制器命令仍归 BSP。
- [USB xHCI、HID 键鼠、绝对坐标与根端口热插拔](../development/usb.md)。（初版完成，QEMU）
- [PCI MSI、HDA 输出、进程混音、文件与管道播放](../development/audio.md)。（初版完成，QEMU）
- [SATA AHCI 数据盘、DMA 读写、刷新、故障恢复和 FAT32](../development/pci.md)。（初版完成，QEMU）
- 按需扩展 USB 设备、集线器、音频路由与存储控制器支持。
- [virtio-net、e1000、DHCPv4、ARP、ICMP 和 UDP](../development/network.md)。（QEMU 初版完成，`--network`）
- [virtio-rng 与 DNS A 记录、别名追查](../api/network.md)。（UDP 初版完成，`--network`）
- [TCP、DNS 截断回退和双向 Shell 流传输](../development/network.md)。（初版完成，`--network`、`--headless --net`，保留实机与长期验收）
- [用户态 aid、结构化操作、桌面确认和会话审计](../development/automation.md)。（网关初版完成，`--shell`、`--automation`）
- [独立离线意图模型、受限响应进程和拒识验收](../development/automation.md)。（初版完成，保留模型覆盖、权限与审计扩展）
- [动态链接](../api/runtime-linking.md)已接入只读归档 PIE、启动时 TLS、版本化 SONAME 和 RELRO。
  以 `calc` 管道、传递依赖、构造析构、故障隔离和缺库拒绝验收。
- [应用包、并列运行库、安装、切换和回滚](../development/packages.md)。（单用户初版，`--packages` 验证中断恢复和两个不兼容 ABI，保留发布者验证与管理界面）
- [稳定 ABI 与旧程序持续兼容](compatibility-policy.md)。已有 x86-64 查询和固定样本，保留稳定发布与旧应用、数据扩展验证。
- 启动归档的只读子目录和公共头、命令源码目录。（初版完成，`--programs`、`--files`、`--file-manager`）
- [自举工具链](../development/native-compiler.md)。C 子集编译器在机内自编译，并从 SDK 原始源码重建六个系统命令、Shell 及启动归档工具。已接入 ELF 目标文件、跨文件链接和 LLD 互操作验收（`--toolchain`）。机内汇编覆盖用户态两种入口与普通内核全部 7 个汇编目标。机内编译器从原始源码生成启动地址检查、公共内存操作、UTF-8 编解码、启动画面、ACPI 查表和 HPET 时钟六个 C 目标，机内链接器按输入清单将它们与汇编目标及其余 66 个 Clang 目标链接成内核，机内构建的 `mkinit` 生成 newc 启动归档。核对 LLD 结果及完整归档后，用两份机内产物启动并验收 USB 桌面。已支持零初始化 TLS 和静态 ELF，重启后运行用原版 libc 重建的编译器和 Shell。后续补全汇编、其他系统程序、其余内核 C 编译及完整介质重建。
- [virtio-gpu 二维显示](../development/virtio-gpu.md)已接入桌面，支持局部刷新、复位后整屏恢复和串口回退。使用 QEMU 二维后端和软件合成。
- [VirGL](../development/virtio-gpu.md) 已在第二块虚拟显卡上渲染 100%、125%、150% 的桌面更新区域，读回到 VGA，设备失效时保留键鼠交互。
- VirGL 已支持背景、八个窗口、桌面控件和指针的透明度合成。用 `--virgl --windows` 验收遮挡、恢复与回收。
- F6 窗口切换器支持直立窗口的透视变换、深度遮挡和空间命中。用 `--virgl --windows` 验证重叠区选取、最小化恢复和预览中断。
- 保留自由视角、立体显示与跟踪、加速画面直接输出、真机验收和 VR Shell。
