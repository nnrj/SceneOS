# 仓库结构与源码索引

要改某个功能，可以从下面的索引找到程序入口和它用到的模块。想了解启动顺序、进程关系或按键如何触发画面更新，见[系统架构](../project/architecture.md)。

[目录总览](#目录总览) · [内置图形应用](#内置图形应用) · [桌面与窗口](#桌面与窗口) · [文字与输入法](#文字与输入法) · [命令行程序](#命令行程序) · [系统服务](#系统服务) · [内核与设备驱动](#内核与设备驱动) · [运行库与工具链](#运行库与工具链) · [构建与验证](#构建与验证)

## 目录总览

除表头注明基准目录外，源码路径从 SceneOS 仓库根目录算起。以 `/` 开头的路径在 SceneOS 系统内。例如，
`/bin/browse` 来自 [user/programs/browse.c](../../../user/programs/browse.c)，宿主机上的构建产物是 `build/<preset>/bin/browse.elf`。

```text
boot/                   Limine 引导配置
cmake/toolchains/       宿主交叉编译工具链
include/scene/          内核与用户态共用的 ABI、键码、文本接口和归档限制
common/                 两侧共用的内存操作、键位映射和 UTF-8 编解码
kernel/include/scene/   内核模块之间的接口
kernel/src/             内核入口、平台、内存、调度、驱动、文件系统和测试
kernel/linker/          内核链接脚本
user/programs/          内置程序的编译入口和专项测试程序
user/desktop/           窗口管理、桌面 Shell 和合成
user/browser/           Files 的列表、文本和视图
user/graphics/          绘图、字体、排版、拼音和指针
user/include/           用户态库、窗口协议和控件头文件
user/libc/              系统调用封装与共享的用户态功能
user/arch/x86_64/       用户态入口和系统调用汇编
user/network/           用户态网络协议栈
user/automation/        自动化网关、策略、模型和确认流程
user/loader/            动态链接、运行库解析和应用包
user/compiler/          机内 C 编译器、汇编器和链接器
user/units/             不同版本的单位换算应用与库
user/examples/          机内编译示例
tools/                  宿主构建、启动介质、资源生成和回归工具
compat/x86_64/          ABI 基线和历史二进制样本
third_party/            Limine、字体、Unicode 和输入数据
docs/zh/  docs/en/      并列维护的项目、开发和 API 文档
.github/workflows/      持续集成
```

`build/` 存放生成物，`.scene-sdk/` 存放本地工具缓存，两者均不入库。第三方来源和许可见 [THIRD_PARTY.md](../../../THIRD_PARTY.md)。相邻的 NNOS 仅供只读参考，禁止复制其构建产物或整棵源码树。

## 内置图形应用

开始菜单里的五个应用登记在 [user/desktop/windows.c](../../../user/desktop/windows.c) 的 `applications[]`。
窗口名称、系统内路径和源码文件名有时不同。桌面本身的入口见[桌面与窗口](#桌面与窗口)。

| 窗口与程序 | 源码入口 | 功能与相关实现 |
| --- | --- | --- |
| 终端 Terminal `/bin/terminal` | [`user/programs/terminal.c`](../../../user/programs/terminal.c) | 窗口行列调整、滚动回看、命令历史、选区和字号。`start_shell()` 启动的 Shell 见 [`user/programs/sh.c`](../../../user/programs/sh.c) |
| 计数器 Counter `/bin/counter` | [`user/programs/counter.c`](../../../user/programs/counter.c) | 计数、重置、指针与键盘操作。按钮可参考 [`user/include/buttons.h`](../../../user/include/buttons.h) |
| 计算器 Calculator `/bin/calculator` | [`user/programs/calculator.c`](../../../user/programs/calculator.c) | 图形计算器和按键处理。与命令行 `calc` 共用 [`user/libc/arithmetic.c`](../../../user/libc/arithmetic.c) |
| 文件管理器 Files `/bin/browse` | [`user/programs/browse.c`](../../../user/programs/browse.c) | 目录导航、地址栏、预览、复制、移动、重命名和删除。文件复制共用 [`user/libc/copy.c`](../../../user/libc/copy.c) |
| 设置 Settings `/bin/settings` | [`user/programs/settings.c`](../../../user/programs/settings.c) | 设置表单、未应用的修改和关闭确认。提交与持久化由桌面处理，见 [`user/desktop/preferences.c`](../../../user/desktop/preferences.c) |

**修改文件管理器时**，从 `browse.c` 的 `handle()` 和 `act()` 跟进具体操作。
[文件管理器状态](../../../user/browser/browser.h)、[目录读取与滚动](../../../user/browser/list.c)、[地址与文件名编辑](../../../user/browser/text.c)、[列表和对话框绘制](../../../user/browser/view.c)分开维护。
[files.c](../../../user/programs/files.c) 仅供 `--files` 回归使用。

## 桌面与窗口

`/bin/desktop` 的主循环在 [user/programs/desktop.c](../../../user/programs/desktop.c)。`keyboard()`、`input()` 和 `route_pointer()` 分派输入，`draw_window()` 绘制标题栏和窗口边框，`compose()` 合成画面。
[窗口协议](../../../user/include/window.h)由客户端与桌面共享，[windows.h](../../../user/desktop/windows.h)定义桌面私有的窗口状态。

| 要找的行为 | 源码（相对 `user/`） |
| --- | --- |
| 应用登记和启动、焦点、最小化、关闭、事件队列与进程回收 | [`desktop/windows.c`](../../../user/desktop/windows.c) |
| 开始菜单搜索、任务栏、预览与 Win 组合键 | [`desktop/start.c`](../../../user/desktop/start.c)、[`desktop/launcher.c`](../../../user/desktop/launcher.c) |
| 桌面图标拖放与 `/data/ICONS.CFG`、各处复用的图标绘制 | [`desktop/shortcuts.c`](../../../user/desktop/shortcuts.c)、[`desktop/icons.c`](../../../user/desktop/icons.c) |
| 窗口移动、拖边缩放、最大化、贴边和还原 | [`desktop/geometry.c`](../../../user/desktop/geometry.c) |
| 右键菜单、Alt+空格、Shift+F10 与菜单命令分发 | [`desktop/system_menu.c`](../../../user/desktop/system_menu.c) |
| Alt+Tab、F7、缩略图与 F6 透视切换 | [`desktop/switcher.c`](../../../user/desktop/switcher.c) |
| DPI、逻辑坐标与物理像素、客户区尺寸、显示提交和图层缓存 | [`desktop/output.c`](../../../user/desktop/output.c)、[`desktop/layers.c`](../../../user/desktop/layers.c) |
| 主题、输入偏好、`/data/SCENE.CFG` 的读写和冲突检查 | [`desktop/preferences.c`](../../../user/desktop/preferences.c)、[`include/preferences.h`](../../../user/include/preferences.h)、[`libc/theme.c`](../../../user/libc/theme.c) |
| 按钮捕获、点击释放、Tab 导航、关闭确认和滚动条 | [`desktop/controls.c`](../../../user/desktop/controls.c)、[`include/buttons.h`](../../../user/include/buttons.h)、[`include/dialog.h`](../../../user/include/dialog.h)、[`include/scrollbar.h`](../../../user/include/scrollbar.h) |
| 文本选区、会话剪贴板、文件拖放和客户端分块收发 | [`desktop/selection.c`](../../../user/desktop/selection.c)、[`desktop/clipboard.c`](../../../user/desktop/clipboard.c)、[`desktop/drag.c`](../../../user/desktop/drag.c)、[`libc/clipboard.c`](../../../user/libc/clipboard.c) |

## 文字与输入法

| 功能 | 源码（相对仓库根目录） |
| --- | --- |
| 物理键码、修饰键、布局、死键与 UTF-8 编解码 | [`include/scene/keys.h`](../../../include/scene/keys.h)、[`common/text/keymap.c`](../../../common/text/keymap.c)、[`common/text/utf8.c`](../../../common/text/utf8.c) |
| 拼音候选、词组和 Unicode 码点输入 | [`user/graphics/pinyin.c`](../../../user/graphics/pinyin.c)、[`user/graphics/phrases.c`](../../../user/graphics/phrases.c)、[`user/desktop/codepoint.c`](../../../user/desktop/codepoint.c) |
| 字形加载、字符宽度、轮廓光栅化、抗锯齿与字号度量 | [`user/graphics/cells.c`](../../../user/graphics/cells.c)、[`user/graphics/outline.c`](../../../user/graphics/outline.c)、[`user/include/font.h`](../../../user/include/font.h) |
| 字素簇与 NFC、文本行、双向排版和阿拉伯连写 | [`user/graphics/unicode.c`](../../../user/graphics/unicode.c)、[`user/graphics/text_run.c`](../../../user/graphics/text_run.c)、[`user/graphics/bidi.c`](../../../user/graphics/bidi.c)、[`user/graphics/joining.c`](../../../user/graphics/joining.c) |
| 绘图原语、文字上色、桌面壁纸和鼠标指针 | [`user/graphics/draw.c`](../../../user/graphics/draw.c)、[`user/include/draw.h`](../../../user/include/draw.h) |
| 离线字体、词表、Unicode 和方向表生成 | [`tools/text_assets.py`](../../../tools/text_assets.py)、[`tools/outline_font.py`](../../../tools/outline_font.py)、[`tools/unicode_tables.py`](../../../tools/unicode_tables.py)、[`tools/direction_tables.py`](../../../tools/direction_tables.py) |

## 命令行程序

命令解析、管道、重定向和等待子进程都在 [sh.c](../../../user/programs/sh.c)。`cd`、`help` 和 `exit` 是 `execute()` 内部处理的命令。
输入 `echo hello | upper` 时，`pipeline()` 用管道连接两个独立程序，终端负责显示输出。

| 程序 | 源码入口 | 作用与关联源码 |
| --- | --- | --- |
| `/bin/sh` | [`user/programs/sh.c`](../../../user/programs/sh.c) | 交互式 Shell、`-c` 命令和 `-e` 批处理 |
| `/bin/echo`、`/bin/cat` | [`user/programs/echo.c`](../../../user/programs/echo.c)、[`user/programs/cat.c`](../../../user/programs/cat.c) | 输出参数、读取文件或标准输入 |
| `/bin/upper`、`/bin/wc` | [`user/programs/upper.c`](../../../user/programs/upper.c)、[`user/programs/wc.c`](../../../user/programs/wc.c) | ASCII 字母转大写、统计行数、词数和字节数 |
| `/bin/ls`、`/bin/pwd` | [`user/programs/ls.c`](../../../user/programs/ls.c)、[`user/programs/pwd.c`](../../../user/programs/pwd.c) | 列目录、显示工作目录 |
| `/bin/mkdir`、`/bin/rmdir`、`/bin/rm` | [`user/programs/mkdir.c`](../../../user/programs/mkdir.c)、[`user/programs/rmdir.c`](../../../user/programs/rmdir.c)、[`user/programs/rm.c`](../../../user/programs/rm.c) | 创建目录、删除空目录、删除文件。共用 [`user/include/path_tool.h`](../../../user/include/path_tool.h) |
| `/bin/cp`、`/bin/mv` | [`user/programs/cp.c`](../../../user/programs/cp.c)、[`user/programs/mv.c`](../../../user/programs/mv.c) | 复制、移动和改名。目标路径处理见 [`user/include/transfer_tool.h`](../../../user/include/transfer_tool.h) |
| `/bin/sleep` | [`user/programs/sleep.c`](../../../user/programs/sleep.c) | 按给定时长休眠 |
| `/bin/calc` | [`user/programs/calc.c`](../../../user/programs/calc.c) | 动态链接的命令行计算器。表达式求值见 [`user/libc/arithmetic.c`](../../../user/libc/arithmetic.c) |
| `/bin/cpu`、`/bin/lspci`、`/bin/abi` | [`user/programs/cpu.c`](../../../user/programs/cpu.c)、[`user/programs/lspci.c`](../../../user/programs/lspci.c)、[`user/programs/abi.c`](../../../user/programs/abi.c) | 查询或设置 CPU 亲和性、查看 PCI 设备、查询系统调用支持 |
| `/bin/play` | [`user/programs/play.c`](../../../user/programs/play.c) | 读取 WAV、转换采样率并提交 PCM |
| `/bin/net` | [`user/programs/net.c`](../../../user/programs/net.c) | 网络诊断和收发。客户端接口和域名解析见 [`user/libc/net.c`](../../../user/libc/net.c)、[`user/libc/dns.c`](../../../user/libc/dns.c) |
| `/bin/ai` | [`user/programs/ai.c`](../../../user/programs/ai.c) | 自动化命令行客户端。请求封装见 [`user/libc/automation.c`](../../../user/libc/automation.c) |
| `/bin/pkg` | [`user/programs/pkg.c`](../../../user/programs/pkg.c) | 应用包检查、安装、运行、版本切换与回滚 |
| `/bin/cc` | [`user/programs/cc.c`](../../../user/programs/cc.c) | 机内 C 编译、汇编与链接。`cc.c` 包含各模块，`main()` 在 [`user/compiler/driver.c`](../../../user/compiler/driver.c) |
| `/bin/mkinit` | [`user/programs/mkinit.c`](../../../user/programs/mkinit.c) | 按清单生成 newc 启动归档，默认读取 `/share/sdk/boot.list` |

## 系统服务

[program.c](../../../kernel/src/core/program.c) 中的 `scene_program_boot()` 启动系统进程，`launch()` 根据已解析的映像和调用者决定特殊权限。
下表也列出由 `aid` 启动的分类器，以及随动态程序装入的解释器。

| 程序 | 源码入口 | 职责 |
| --- | --- | --- |
| `/bin/init` | [`user/programs/init.c`](../../../user/programs/init.c) | 启动和等待桌面，在串口模式中运行 Shell |
| `/bin/desktop` | [`user/programs/desktop.c`](../../../user/programs/desktop.c) | 窗口服务、桌面 Shell、输入分派和合成 |
| `/bin/netd` | [`user/programs/netd.c`](../../../user/programs/netd.c) | 网络服务循环。协议栈在 [`user/network/`](../../../user/network/) |
| `/bin/aid` | [`user/programs/aid.c`](../../../user/programs/aid.c) | 自动化服务，请求解析、策略和审计见 [`user/automation/gateway.c`](../../../user/automation/gateway.c)、[`user/automation/actions.c`](../../../user/automation/actions.c) |
| `/bin/intent` | [`user/programs/intent.c`](../../../user/programs/intent.c) | 受限的本地意图分类进程。分类逻辑见 [`user/automation/classifier.c`](../../../user/automation/classifier.c) |
| `/bin/ld-scene` | [`user/programs/ld-scene.c`](../../../user/programs/ld-scene.c) | 动态程序的解释器，在目标进程内完成链接。启动逻辑见 [`user/loader/start.c`](../../../user/loader/start.c) |

内核负责**网络**设备和 DMA。`netd` 处理 [IPv4 和 ARP](../../../user/network/ipv4.c)、[DHCP](../../../user/network/dhcp.c)、[请求与 UDP](../../../user/network/service.c)、[TCP 协议](../../../user/network/tcp.c)和[流操作](../../../user/network/stream.c)。见[网络接口](../api/network.md)。

**自动化**的请求格式见 [scene.ai/1 协议](../api/ai-operation-protocol.md)和 [JSON 模式](../../scene.ai-1.schema.json)。
[解析器](../../../user/automation/json.c)处理 JSON，[提案模块](../../../user/automation/propose.c)启动并查询 `intent`。
[宿主工具](../../../tools/intent_model.py)根据[意图数据](../../../user/automation/intents.json)生成分类索引。
确认流程分为[服务端请求](../../../user/automation/review.c)和[桌面确认与历史](../../../user/desktop/review.c)。

## 内核与设备驱动

[Limine 配置](../../../boot/limine.conf)指定启动文件，[内核链接脚本](../../../kernel/linker/x86_64.ld)指定入口 [kmain](../../../kernel/src/main.c)。
模块接口在 [kernel/include/scene/](../../../kernel/include/scene/)，
普通构建和专项测试的源文件清单见 [kernel/CMakeLists.txt](../../../kernel/CMakeLists.txt)。

### 平台与内核核心

| 职责 | 源码（相对 `kernel/src/`） |
| --- | --- |
| Limine 信息采集、固件和设备地址范围校验 | [`boot/limine_boot.c`](../../../kernel/src/boot/limine_boot.c)、[`boot/ranges.c`](../../../kernel/src/boot/ranges.c) |
| GDT、TSS、IDT 和异常入口 | [`arch/x86_64/descriptors.c`](../../../kernel/src/arch/x86_64/descriptors.c)、[`arch/x86_64/descriptors.asm`](../../../kernel/src/arch/x86_64/descriptors.asm)、[`arch/x86_64/exceptions.c`](../../../kernel/src/arch/x86_64/exceptions.c)、[`arch/x86_64/exceptions.asm`](../../../kernel/src/arch/x86_64/exceptions.asm) |
| ACPI 表、MADT、APIC 和多核启动 | [`arch/x86_64/acpi.c`](../../../kernel/src/arch/x86_64/acpi.c)、[`arch/x86_64/madt.c`](../../../kernel/src/arch/x86_64/madt.c)、[`arch/x86_64/apic.c`](../../../kernel/src/arch/x86_64/apic.c)、[`arch/x86_64/smp.c`](../../../kernel/src/arch/x86_64/smp.c) |
| 中断入口、分派、IRQ 注册和停机 | [`arch/x86_64/interrupts.asm`](../../../kernel/src/arch/x86_64/interrupts.asm)、[`arch/x86_64/interrupts.c`](../../../kernel/src/arch/x86_64/interrupts.c)、[`core/irq.c`](../../../kernel/src/core/irq.c)、[`arch/x86_64/halt.asm`](../../../kernel/src/arch/x86_64/halt.asm) |
| PIT、HPET、TSC、单调时钟与跨核偏移校正 | [`arch/x86_64/timer.c`](../../../kernel/src/arch/x86_64/timer.c)、[`arch/x86_64/hpet.c`](../../../kernel/src/arch/x86_64/hpet.c)、[`arch/x86_64/tsc.c`](../../../kernel/src/arch/x86_64/tsc.c)、[`core/clock.c`](../../../kernel/src/core/clock.c) |
| 本地定时器、空闲唤醒和定时回调队列 | [`core/local_timer.c`](../../../kernel/src/core/local_timer.c)、[`core/timer_queue.c`](../../../kernel/src/core/timer_queue.c) |
| 物理页和保留区、页表、私有地址空间和匿名映射 | [`memory/physical.c`](../../../kernel/src/memory/physical.c)、[`arch/x86_64/paging.c`](../../../kernel/src/arch/x86_64/paging.c)、[`memory/regions.c`](../../../kernel/src/memory/regions.c) |
| 跨核内存锁、堆和 slab 缓存 | [`memory/guard.c`](../../../kernel/src/memory/guard.c)、[`memory/heap.c`](../../../kernel/src/memory/heap.c)、[`memory/slab.c`](../../../kernel/src/memory/slab.c) |
| 线程调度、抢占、等待队列、辅助核调度 | [`core/thread.c`](../../../kernel/src/core/thread.c)、[`core/parallel.c`](../../../kernel/src/core/parallel.c) |
| 上下文创建与切换、进入用户态 | [`arch/x86_64/context.c`](../../../kernel/src/arch/x86_64/context.c)、[`arch/x86_64/context.asm`](../../../kernel/src/arch/x86_64/context.asm)、[`arch/x86_64/user.asm`](../../../kernel/src/arch/x86_64/user.asm) |
| 启动归档索引、ELF64 装载和程序启动 | [`core/initramfs.c`](../../../kernel/src/core/initramfs.c)、[`core/elf.c`](../../../kernel/src/core/elf.c)、[`core/program.c`](../../../kernel/src/core/program.c) |
| 进程创建、权限、退出回收、系统调用分派 | [`core/process.c`](../../../kernel/src/core/process.c)、[`core/syscall.c`](../../../kernel/src/core/syscall.c) |
| 异步邮箱、同步请求和服务登记 | [`core/ipc.c`](../../../kernel/src/core/ipc.c)、[`core/request.c`](../../../kernel/src/core/request.c) |
| 内核日志、串口控制台与串口硬件 | [`core/log.c`](../../../kernel/src/core/log.c)、[`core/console.c`](../../../kernel/src/core/console.c)、[`arch/x86_64/serial.c`](../../../kernel/src/arch/x86_64/serial.c) |

### 存储、输入和设备

| 职责 | 源码（相对 `kernel/src/`） |
| --- | --- |
| VFS 路径解析、文件描述符、管道和文件操作 | [`fs/vfs.c`](../../../kernel/src/fs/vfs.c) |
| FAT32 数据与目录、VFAT 长文件名、扇区日志和恢复 | [`fs/fat32.c`](../../../kernel/src/fs/fat32.c)、[`fs/fat_name.c`](../../../kernel/src/fs/fat_name.c)、[`fs/fat_transaction.c`](../../../kernel/src/fs/fat_transaction.c) |
| 块请求队列、ATA PIO、AHCI 和 virtio-blk | [`core/block.c`](../../../kernel/src/core/block.c)、[`arch/x86_64/ata.c`](../../../kernel/src/arch/x86_64/ata.c)、[`drivers/ahci.c`](../../../kernel/src/drivers/ahci.c)、[`drivers/virtio_block.c`](../../../kernel/src/drivers/virtio_block.c) |
| PCI 配置访问、枚举、资源、DMA 和 MSI/MSI-X | [`arch/x86_64/pci.c`](../../../kernel/src/arch/x86_64/pci.c)、[`drivers/pci.c`](../../../kernel/src/drivers/pci.c)、[`drivers/pci_driver.c`](../../../kernel/src/drivers/pci_driver.c) |
| virtio PCI 传输与随机数设备 | [`drivers/virtio_pci.c`](../../../kernel/src/drivers/virtio_pci.c)、[`drivers/virtio_rng.c`](../../../kernel/src/drivers/virtio_rng.c) |
| 输入队列、兼容文本转换、按键与修饰键状态 | [`core/input.c`](../../../kernel/src/core/input.c)、[`core/text_input.c`](../../../kernel/src/core/text_input.c)、[`drivers/input/key_state.c`](../../../kernel/src/drivers/input/key_state.c) |
| PS/2 控制器、键盘和鼠标 | [`drivers/input/ps2_controller.c`](../../../kernel/src/drivers/input/ps2_controller.c)、[`drivers/input/ps2_keyboard.c`](../../../kernel/src/drivers/input/ps2_keyboard.c)、[`drivers/input/ps2_mouse.c`](../../../kernel/src/drivers/input/ps2_mouse.c) |
| PS/2 扫描码与鼠标包解码 | [`drivers/input/ps2_keyboard_protocol.c`](../../../kernel/src/drivers/input/ps2_keyboard_protocol.c)、[`drivers/input/ps2_mouse_protocol.c`](../../../kernel/src/drivers/input/ps2_mouse_protocol.c) |
| xHCI、USB 热插拔和 HID 键鼠报告 | [`drivers/xhci.c`](../../../kernel/src/drivers/xhci.c)、[`drivers/usb.c`](../../../kernel/src/drivers/usb.c)、[`drivers/input/usb_hid.c`](../../../kernel/src/drivers/input/usb_hid.c) |
| 启动画面、显示授权、输入读取与画面提交 | [`graphics/framebuffer.c`](../../../kernel/src/graphics/framebuffer.c)、[`graphics/display.c`](../../../kernel/src/graphics/display.c) |
| virtio-gpu 和 VirGL 渲染 | [`drivers/virtio_gpu.c`](../../../kernel/src/drivers/virtio_gpu.c)、[`drivers/virgl.c`](../../../kernel/src/drivers/virgl.c) |
| 网卡服务、virtio-net 和 e1000 | [`core/nic.c`](../../../kernel/src/core/nic.c)、[`drivers/virtio_net.c`](../../../kernel/src/drivers/virtio_net.c)、[`drivers/e1000.c`](../../../kernel/src/drivers/e1000.c) |
| 音频队列、混音与 HDA 输出 | [`core/audio.c`](../../../kernel/src/core/audio.c)、[`drivers/hda.c`](../../../kernel/src/drivers/hda.c) |

追踪**文件复制**时，可从 Files 或 `cp` 共用的 [copy_file](../../../user/libc/copy.c) 开始。
[运行库](../../../user/libc/runtime.c)封装读写请求，内核 `scene_syscall()` 转到 `scene_vfs_call()`。
只读启动文件由归档提供，`/data` 上的写入经过 FAT32、块层和所选磁盘驱动。版本与发布语义见[存储接口](../api/storage.md)。

## 运行库与工具链

**跟踪一个系统调用**时，先在 [abi.h](../../../include/scene/abi.h) 查编号和参数结构，再看 [scene.h](../../../user/include/scene.h) 的用户态声明。
[libc/runtime.c](../../../user/libc/runtime.c) 调用 [scene_raw_call](../../../user/arch/x86_64/runtime.asm)，执行 `int 0x81` 进入[中断桩](../../../kernel/src/arch/x86_64/interrupts.asm)。
[中断分派](../../../kernel/src/arch/x86_64/interrupts.c)处理快速路径和权限检查，常规调用进入 [scene_syscall](../../../kernel/src/core/syscall.c)。见[进程与系统调用](../api/process.md)。

| 功能 | 源码 |
| --- | --- |
| 静态 ELF64 布局、`_start` 调用 `main()` | [`user/x86_64.ld`](../../../user/x86_64.ld)、[`user/arch/x86_64/runtime.asm`](../../../user/arch/x86_64/runtime.asm) |
| 共用内存操作与用户态字符串函数 | [`common/arch/x86_64/memory.asm`](../../../common/arch/x86_64/memory.asm)、[`common/memory.c`](../../../common/memory.c)、[`user/libc/string.c`](../../../user/libc/string.c) |
| 动态目标和共享库构建规则、ELF 映射、动态表与重定位 | [`user/loader/runtime.cmake`](../../../user/loader/runtime.cmake)、[`user/loader/image.c`](../../../user/loader/image.c)、[`user/loader/dynamic.c`](../../../user/loader/dynamic.c)、[`user/loader/relocate.c`](../../../user/loader/relocate.c) |
| 依赖查找、程序启动、线程局部存储 | [`user/loader/search.c`](../../../user/loader/search.c)、[`user/loader/start.c`](../../../user/loader/start.c)、[`user/loader/tls.c`](../../../user/loader/tls.c) |
| 包格式、版本存储和宿主打包 | [`user/loader/package.c`](../../../user/loader/package.c)、[`user/loader/store.c`](../../../user/loader/store.c)、[`tools/package.py`](../../../tools/package.py) |
| 示例包 `/share/units1.spk` 和 `/share/units2.spk` 的应用与库 | [`user/units/main.c`](../../../user/units/main.c)、[`user/units/units.c`](../../../user/units/units.c) |
| 机内 C 预处理、词法、声明与表达式 | [`user/compiler/preprocess.c`](../../../user/compiler/preprocess.c)、[`user/compiler/lexer.c`](../../../user/compiler/lexer.c)、[`user/compiler/declaration.c`](../../../user/compiler/declaration.c)、[`user/compiler/expression.c`](../../../user/compiler/expression.c) |
| AMD64 代码生成、目标文件读写和链接、ELF64 输出 | [`user/compiler/amd64.c`](../../../user/compiler/amd64.c)、[`user/compiler/object.c`](../../../user/compiler/object.c)、[`user/compiler/elf.c`](../../../user/compiler/elf.c) |
| 汇编宏展开、指令编码和内核链接 | [`user/compiler/macros.c`](../../../user/compiler/macros.c)、[`user/compiler/assembler.c`](../../../user/compiler/assembler.c)、[`user/compiler/kernel.c`](../../../user/compiler/kernel.c) |
| 启动归档限制和清单、机内编译示例 `/share/primes.c` | [`include/scene/newc.h`](../../../include/scene/newc.h)、[`tools/newc.py`](../../../tools/newc.py)、[`user/examples/primes.c`](../../../user/examples/primes.c) |

`calc` 是动态程序，依赖 `/share/scene-arithmetic@1` 和 `/share/scene-c@1`。图形计算器 `calculator` 将同一份运算代码静态编入自身。详见[动态链接](../api/runtime-linking.md)、[应用包](packages.md)与[机内编译器](native-compiler.md)。

## 构建与验证

要判断一个程序**是否随系统提供**，依次核对构建、打包和启动三个位置。

1. [顶层 CMake](../../../CMakeLists.txt)、[构建预设](../../../CMakePresets.json)和[交叉工具链](../../../cmake/toolchains/x86_64-clang.cmake)配置构建。[user/CMakeLists.txt](../../../user/CMakeLists.txt) 中的 `scene_user_program(name)` 从 `user/programs/<name>.c` 建立目标，`target_sources` 列出配套模块。动态程序还要看 [runtime.cmake](../../../user/loader/runtime.cmake)。
2. [tools/scenectl.py](../../../tools/scenectl.py) 的 `prepare_boot_tree()` 选出普通启动的 34 个 `/bin` 程序和 `/share` 资源，`initramfs_bytes()` 生成归档内容，最终写到 `build/<preset>/media-root/boot/initramfs.cpio`。在 SceneOS 中执行 `ls /bin` 查看程序，`cat /share/sdk/boot.list` 查看归档清单。
3. 开始菜单读取 [应用表 `applications[]`](../../../user/desktop/windows.c)，搜索别名在 [start.c](../../../user/desktop/start.c)。Shell 通过 [resolve_command()](../../../user/programs/sh.c) 解析命令名。系统进程见[系统服务](#系统服务)。

**区分运行代码和测试代码**时，检查 [user/CMakeLists.txt](../../../user/CMakeLists.txt) 的 `SCENEOS_*_SELF_TEST` 条件。
例如 `--programs` 使用 [lifecycle.c](../../../user/programs/lifecycle.c)，并为桌面加入 [Unicode 一致性](../../../user/graphics/conformance.c)和[双向排版测试](../../../user/graphics/bidi_test.c)。
`--shell` 的测试入口是 [commands.c](../../../user/programs/commands.c)。内核测试在 [kernel/src/tests/](../../../kernel/src/tests/)，历史程序与 ABI 基线在 [compat/x86_64/](../../../compat/x86_64/)。

**宿主脚本**从仓库根目录运行，实际命令都交给 [scenectl.py](../../../tools/scenectl.py)。
Windows 使用 [bootstrap.ps1](../../../bootstrap.ps1)、[build.ps1](../../../build.ps1)、[run.ps1](../../../run.ps1) 准备工具、编译和启动。
Linux 和 macOS 对应 [bootstrap.sh](../../../bootstrap.sh)、[build.sh](../../../build.sh)、[run.sh](../../../run.sh)。

以下每个选项单独接在 `python tools/scenectl.py smoke` 后面，例如 `python tools/scenectl.py smoke --file-manager`。

| 验证范围 | 可选的专项测试 |
| --- | --- |
| 普通桌面、快捷键、窗口尺寸、显示模式 | `--desktop`、`--windows`、`--resize`、`--display-mode` |
| 图标、开始菜单与任务栏、设置 | `--shortcuts`、`--launcher`、`--settings` |
| Files 窗口、文件操作、剪贴板和拖放 | `--file-manager`、`--files`、`--clipboard`、`--drag-drop` |
| Unicode 输入、拼音词组和双向排版 | `--codepoints`、`--phrases`、`--bidi` |
| 进程、消息、程序装载和多核 | `--process`、`--ipc`、`--programs`、`--smp` |
| 命令行、旧版兼容与应用包 | `--shell`、`--packages` |
| 自动化、网络与音频 | `--automation`、`--network`、`--audio` |

桌面键鼠注入和截图检查在 [desktop_check.py](../../../tools/desktop_check.py)，QEMU 通信在 [qemu_monitor.py](../../../tools/qemu_monitor.py)，测试盘检查在 [data_disk.py](../../../tools/data_disk.py)。ABI 校验见 [abi_check.py](../../../tools/abi_check.py)，自举回归见 [toolchain_check.py](../../../tools/toolchain_check.py)。完整组合见 [CI](../../../.github/workflows/build.yml) 和[构建运行指南](build-and-run.md)。

