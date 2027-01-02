# 构建、运行与环境引导

## 主机工具

- Python 3.10+
- CMake 3.25+
- Ninja
- Clang 与 LLD
- NASM
- QEMU（必需）
- Bochs（可选）
- 制作发布 ISO：Linux/macOS 或 CI 中的 xorriso

运行诊断：

```text
python tools/scenectl.py doctor
```

工具不在 PATH 时可设置 `SCENEOS_CMAKE`、`SCENEOS_NINJA`、
`SCENEOS_CLANG`、`SCENEOS_LLD`、`SCENEOS_NASM`、
`SCENEOS_XORRISO`、`SCENEOS_QEMU` 或 `SCENEOS_BOCHS`，值为对应
可执行文件的绝对路径。Windows 下还会自动查找 WinGet Links 以及 CMake、
LLVM、QEMU 的标准安装目录。

## 项目本地 bootstrap

Windows：

```powershell
.\bootstrap.ps1
```

Linux：

```sh
./bootstrap.sh
```

当前 bootstrap 只下载经过大小和 SHA-256 校验的固定版 Limine 到
`.scene-sdk/`。它不安装或修改其他主机工具，不要求管理员权限，不修改注册表、
全局 PATH、shell profile 或系统目录。

## 构建和运行

```powershell
.\build.ps1
.\run.ps1
python tools/scenectl.py smoke
python tools/scenectl.py smoke --page-fault
.\run.ps1 --emulator bochs
```

```sh
./build.sh
./run.sh
python3 tools/scenectl.py smoke
./run.sh --emulator bochs
```

直接使用底层工具：

```text
cmake --preset dev
cmake --build --preset dev
python tools/scenectl.py image
python tools/scenectl.py run
```

Windows 下 `run` 自动使用 QEMU + EDK2 的 UEFI 虚拟 FAT 介质，仍可一键
运行。`image` 使用 xorriso 产生可发布 ISO，推荐在 Linux/macOS 或 CI 中
执行。Bochs 目前仍要求 ISO。

不使用 oscdimg 生成 SceneOS 镜像。其官方二进制会声明仅许可用于生成
Microsoft 授权内容，而 SceneOS 不应默认假设拥有该授权。检测到 oscdimg 时，
`doctor` 只报告并忽略它。

所有生成物位于 `build/<preset>/`。构建不复制文件到 `nnos`，不覆盖源文件，
不写入虚拟机工具目录。

移动仓库后，旧的 CMake 缓存仍可能引用原来的绝对路径。可在新仓库目录执行：

```powershell
python tools/scenectl.py build --preset dev --fresh
python tools/scenectl.py build --preset release --fresh
```

`--fresh` 使用 CMake 的缓存重建机制，重建所选 preset 下的 `CMakeCache.txt`
和 `CMakeFiles/`，然后重新配置和构建；不清理 `.scene-sdk/` 或历史日志。
`configure` 也支持该选项。它会重置手动缓存配置，随后由当前 preset 和命令参数
重新确定选项。日常构建不需要 `--fresh`。

GitHub Actions 会在临时 Linux runner 中安装工具、构建 ISO，并通过 QEMU 串口
执行启动冒烟测试。该 CI 环境与物理开发机隔离。

## 桌面分辨率

```powershell
.\run.ps1 --resolution 1600x900 --usb
python tools/scenectl.py smoke --display-mode --resolution 1366x768 --usb
python tools/scenectl.py smoke --display-mode --resolution 1920x1080
```

保留默认 1024×768。启动时可选 1366×768、1600×900、1920×1080。
`--resolution` 同时设置引导配置和 QEMU 显示设备，和设置里的缩放比例独立。
QEMU 标准 VGA 在固件报告 1366 时实际只显示 1360 列，因此脚本对这一档自动使用
virtio-gpu 2D。VirGL 依赖标准 VGA，选择其余三档之一。单独制镜像时该参数只请求
引导模式，实际尺寸仍取决于固件和设备。运行中调整宿主窗口不会改动来宾分辨率。

`--display-mode` 读取实际输出尺寸，验证混排命令行、右侧计数器、底部开始菜单、
右下角指针裁剪和移走后的恢复。再只改变缩放，分别按 125% 和 150% 的物理像素
比对已有中英文、数字、任务栏和按钮边界相邻两列。保存到
`build/<preset>/desktop-<宽>x<高>.png` 和 `desktop-<宽>x<高>-150.png`（需 QEMU 支持 PNG）。
Ctrl 加减号和 Ctrl+滚轮改变终端字号后，对照中英文像素、换行和光标位置，
含 125% 和 150% 下的 18 像素字号。另存 `desktop-<宽>x<高>-zoom.png`。
`--bidi` 检查阿拉伯文缩放、连字选择与复位。
原有 `--desktop` 仍按 1024×768 跑完整流程。

## 串口救援模式

```powershell
.\run.ps1 --console
python tools/scenectl.py smoke --console
python tools/scenectl.py smoke --headless
```

运行命令打开 QEMU 串口，等待 `/ $ ` 后输入 `help` 或 `echo hello | upper`。
用 [QEMU 复用键](https://www.qemu.org/docs/master/system/mux-chardev.html)
Ctrl+A 再按 X 退出虚拟机。Windows 宿主键盘编码和快速粘贴受
[QEMU stdio 后端](https://github.com/qemu/qemu/blob/master/chardev/char-win-stdio.c)
限制，建议手动输入 ASCII。串口本身接受 UTF-8。使用 `image --console` 可为 ISO
写入相同启动参数。日常运行与桌面共用项目数据盘。

两项回归均用普通构建与一次性磁盘，默认限时 25 秒。前者在保留显卡时指定模式，
后者移除 VGA 和 i8042 并保留默认配置。脚本通过仅绑定本机的
[QEMU 串口连接](https://www.qemu.org/docs/master/system/invocation.html)
逐轮比对实际输出，覆盖编辑、UTF-8 路径、输入溢出、管道、EOF 和 Shell 重启。

## 验收

`python tools/scenectl.py smoke --smp --cpus 2 --cpu-slots 8 --lapic-scheduler`
配置 2 个在线处理器和 6 个离线插槽。`--cpu-slots` 可选，范围从 `--cpus` 到 8。
默认 Q35 的 APIC 测试核对 MADT 总数、启用数、一个 IOAPIC 和 PIT GSI 2。
[路由验证](interrupts-and-time.md)另含双控制器表测试。

`.\run.ps1 --virtio-disk` 让现有 `/data` 使用现代 virtio-blk。
也可选择 `.\run.ps1 --ahci-disk` 使用独立 SATA 控制器。二选一，普通启动保留 ATA。
`image` 和 `smoke` 支持同名选项。参见[固件变量和独立盘回归](pci.md)。

`.\run.ps1 --virtio-gpu` 在无 VGA 的 QEMU 中用二维显示设备启动桌面，可与 `--usb`
组合。缺省仍用固件帧缓冲。`python tools/scenectl.py smoke --virtio-gpu --desktop`
验证画面、设备复位和键鼠。参见 [virtio-gpu 验收和串口回退](virtio-gpu.md)。
用 `.\run.ps1 --virgl` 试用显卡渲染与缩放，需支持 VirGL 的 QEMU 和 OpenGL 环境。
Windows 启动器需要 Python Tk，串口记录写入 `build/<preset>/virgl.log`。
支持深度绘制时按 F6 预览窗口。左右键、Tab、Shift+Tab 或滚轮选择，回车确认，
也可直接点击窗口。Esc 取消。详见[显示验收](virtio-gpu.md)。

`.\run.ps1 --usb` 关闭 i8042，改用 xHCI 键盘和绝对坐标板。加 `--usb mouse` 选择相对鼠标。
`python tools/scenectl.py smoke --desktop --usb` 检查按键、拔插和像素。参见 [USB 验收](usb.md)。

用 `.\run.ps1 --audio --wav .\sample.wav` 带入自己的 16 位 PCM WAV。
进入终端执行 `play /share/input.wav`。无声回归用 `python tools/scenectl.py smoke --audio`。
参见[音频验收](audio.md)。

用 `.\run.ps1 --net` 或 `.\run.ps1 --net e1000` 启动后运行 `net info`。
通过 `python tools/scenectl.py smoke --network` 在隔离链路上[核对实际收发](network.md)。
通过 `python tools/scenectl.py smoke --automation` [验证自动化、确认与历史](automation.md)。

在普通终端或串口执行 `lspci`。运行 `python tools/scenectl.py smoke --pci` 通过 QMP
核对桥、设备和 BAR。加 `--pci-ports` 覆盖端口回退，详见[固件表和 PCI](pci.md)。

QEMU 串口应输出 `SceneOS kernel bootstrap`、GDT/TSS/IDT、bootloader、内存
映射、`Local APIC + IOAPIC`、IRQ 注册、PIT GSI、硬件 tick、HPET/TSC 时钟源、
定时器队列、首次物理页、PS/2 键盘和 framebuffer 信息。启动画面之后应出现
山景桌面、白色指针、任务栏、Terminal 和 Counter，串口出现 `Desktop ready`。

在 QEMU 窗口内点击以接收输入。终端初始获得焦点。输入 `echo hello | upper`
并回车，应看到 `HELLO` 和新的提示符。点击 **+ 1** 递增，再点 **Reset** 清零。
拖动标题栏移动窗口。悬停和按下最小化、关闭按钮会显示反馈，移出松开取消操作。
点任务栏可最小化、恢复或重开窗口。按住左 Alt，按 Tab 切换，Shift+Tab 反向，
松开 Alt 确认。若宿主截获快捷键，用 F7 打开同一面板，再用方向键和 Enter 或
单击选择。Ctrl+Alt+Tab 也可保持面板打开，Esc 取消。
输入 `exit` 可结束 Shell 和终端。更多命令见[用户程序](user-programs.md)。

终端可拖动四条边和四角调整大小。双击标题栏或按中间按钮最大化和还原。
按 Win+左右键或把终端标题栏拖到屏幕侧边贴靠，Win+上或拖到顶部最大化。
Win+下先还原，普通窗口再按一次最小化。若宿主机截获 Win 键，请使用鼠标或窗口菜单。
从最大化标题栏向下拖可恢复原大小并移动。按 Alt+空格、单击窗口图标或右键标题栏打开窗口菜单。
X 最大化，R 还原，N 最小化，C 关闭。M 移动，S 调整大小，用方向键操作，
按住 Ctrl 微调，Enter 确认，Esc 取消。固定尺寸的窗口会禁用大小相关命令。
终端内用滚轮或 Page Up、Page Down 回看，上下键浏览命令历史并返回草稿。

`python tools/scenectl.py smoke --resize --resolution 1920x1080 --usb` 验证这些操作、
真实 Shell 输出重排和最大化时切换 DPI。也可省略分辨率及 USB 在默认 PS/2 下测试。
支持 PNG 时截图在 `build/<preset>/desktop-<宽>x<高>-window-menu.png` 及同目录的
`desktop-<宽>x<高>-maximized.png` 和 `desktop-<宽>x<高>-snap.png`。普通调整测试限时 120 秒。

Win+E 打开文件管理器，Win+I 打开设置。Win+D 或任务栏最右侧窄条切换显示桌面。
Win+Tab 保留窗口预览，Win+空格切换键盘布局。Win+数字按任务栏位置选择，
按住 Shift 可另开实例。任务栏和开始菜单内按下再移出松开会取消操作。

点击 Start 或按 Win、Ctrl+Esc、F1，上下选择后回车可再开一个应用。试用 Calculator 输入 `5+5`，
点击等号得 10，用 Tab 和 Shift+Tab 在按钮间移动，用空格触发，按 Alt+F4 关闭。标题提示 Input lost 时按 Esc。
`python tools/scenectl.py smoke --windows` 通过普通构建的 PS/2 键鼠与屏幕像素验证
计数器和计算器按钮捕获、左右 Win 键、显示桌面、Alt+Tab、焦点、按钮取消和任务栏、Start、计算器和错误恢复、重复启动的应用各自独立、开满八个窗口后拒绝第九个、
全部关闭后重启终端执行命令。默认限时 75 秒，支持 PNG 时输出
`build/<preset>/desktop-windows.png`、`desktop-alt-tab.png` 和 `desktop-controls.png`。`--programs` 还检查非法注册、旧 OPEN、
满队列通知与关闭次序、终端拒绝不完整命令。`--thread-wait` 核对溢出位置。

用 `python tools/scenectl.py smoke --launcher` 验证开始菜单搜索、无匹配、键盘与鼠标
定位、Win+T、Win+X、预览关闭取消、后台窗口操作、中键多实例和 150% 命中。
可选 `--usb tablet` 或 `--virgl`。支持 PNG 时查看 `build/<preset>/desktop-start.png`、
`desktop-search.png`、`desktop-taskbar.png`、`desktop-task-menu.png` 和
`desktop-start-150.png`。

运行 `python tools/scenectl.py smoke --shortcuts` 检查桌面图标和右键菜单。可加
`--resolution 1366x768 --virtio-gpu --usb tablet`。两次普通启动共用独立测试盘。
首次验证遮挡、取消、交换、双击、键盘、100% 到 150% 的重排和两次保存。
宿主检查布局文件、日志及两份 FAT。重启后由终端改写该文件并验证桌面拒绝覆盖。
带 PNG 支持时截图位于 `build/<preset>/desktop-<宽>x<高>-icons.png`、
`-icon-menu.png` 和 `-icons-150.png`。

用 Win+E 或 Start 打开 [Files](user-programs.md)，F2 改名，F5 刷新，双击或按回车打开。
`python tools/scenectl.py smoke --file-manager` 在普通桌面驱动 Files 和终端，默认限时
150 秒。检查滚动条拖动与取消、滚轮保留选择、跨屏键盘菜单、目录首尾、只读按钮和滚动时
遇到磁盘改写。另验证按钮移出取消、双击、导航、目录失效、焦点、地址栏拖选、
跨目录预览、选区复制和保留扩展名的改名。右键与 Shift+F10 检查目标行、焦点、
不可用命令、移出取消与确认页面。用独立盘验证
同名改写后拒绝删除、预览、中文改名、跨页定位、只读保护、复制、
移动和中途取消。宿主逐字节比对二进制与文本、目录树、日志、两份 FAT 和所有已分配簇。
支持 PNG 时另存 `build/<preset>/desktop-files.png` 和同目录下的 `desktop-navigation.png`、
`desktop-address.png`、`desktop-file-menu.png`、`desktop-scroll.png`。`--files` 另验 255 个汉字的详情
分页和删除预览、编辑字节上限、别名与继承的稳定读描述符。复制测试在最后一次写后由
子进程替换同名目录，核对发布失败、两目录均为空、暂存已清理、重新复制的 1301 字节一致。

`python tools/scenectl.py smoke --clipboard --timeout 145` 用 PS/2 和画面检查选区、
四个程序互传、退出后粘贴及清空。95 个 a 后的汉字跨消息拆分，宿主核对 FAT32 文件名，
虚拟机内 wc 核对绝对路径和换行共 108 字节。还会拖选中英文、跨行输出、组合字符和历史，
用右键菜单与 Ctrl+C 复制并验证原始字节，检查双击、三击和跨窗口释放。另可加 `--usb`。
可选截图为 `build/<preset>/desktop-clipboard.png` 和同目录 `desktop-selection.png`。
`--programs` 检查最大长度、越界字段、错误来源和令牌、重复包、队列不足和超时。

`python tools/scenectl.py smoke --drag-drop` 通过真实指针、按键和屏幕检查取消、
不接收的窗口、带空格路径、旧版本和同名冲突、跨实例拖放、文件剪贴板与目录树移动。
限时 75 秒，宿主核对六项、七簇及两份 FAT。可选截图为 `build/<preset>/desktop-drag.png`。
`--programs` 还验 1023 字节路径、丢包与乱序保护、遮挡、身份、超时和队列压力。

`python tools/scenectl.py smoke --bidi` 通过键盘切到 AR，检查上下文字形、四种 Lam-Alef、
组合标记、连接控制、方向控制符可见性、数字、希伯来字母与括号镜像。选区跨越两个显示区域，
验证复制后的逻辑顺序。再经重定向、cat、Files 预览与改名，宿主检查 FAT 和原始 UTF-8。
截图为可选的 `desktop-bidi.png`。`--programs` 默认限时 25 秒，在用户态执行
Unicode 16 的 BidiTest（按方向展开 770241 组）和 BidiCharacterTest（91707 组），
核对方向、级别与显示顺序至 L2，另测绘制请求拒绝与边界裁剪。

`python tools/scenectl.py smoke --phrases` 在普通桌面验证拼音整词及前缀、分音、
两排独立翻页、撤销和点击。经 Shell 重定向和 Files 预览、改名，由宿主核对
“背景”中的“你好世界”和换行、两份 FAT。可选截图 `desktop-phrases.png`。
`--programs` 遍历词典 38,592 种拼写对应的全部 48,068 个词条并检查候选上限。

`python tools/scenectl.py smoke --codepoints` 注入 PS/2 按键与点击，逐像素对照
四个原始字形，检查非法代理码位、切换焦点、预览修正、单双格混排、选区与粘贴。
另验分解重音、韩文字母合成、连接符序列的移动和一次删除。
终端写入后用 Files 预览、改名，宿主核对分解形式的长文件名、内容与两份 FAT。
可选截图为 `build/<preset>/desktop-unicode.png`。默认限时 75 秒。

`--programs` 在用户态运行 Unicode 16 全部 1093 组字素边界样例与 19965 组
规范化样例的 NFC 检查，另验退格、超长簇和满行重排。`--files` 验证跨页重音和
最大预览内的长序列。普通镜像不打包测试向量。

`python tools/scenectl.py smoke --settings` 两次启动同一临时磁盘，每次默认限时 75 秒。
验证 F8、F9 同步保留草稿，标题栏、Alt+F4 和最小化后的任务菜单关闭，
确认框取消、放弃、跨按钮松开和保存失败。检查 125% 缩放和半速指针点击保存，
切到 150% 后用 Ctrl+S 再次保存，核对终端局部刷新、
Files 主题和配置字节。重启后验证德语布局、恢复默认值和拒绝覆盖外部文件。
首轮串口为 `build/<preset>/settings-first-boot.log`，可选截图为 `desktop-settings.png` 和
`desktop-confirm.png`。
`--programs` 验权限、版本、记录损坏与坐标边界，`--files` 验并发写入冲突。

`python tools/scenectl.py smoke --desktop` 以普通构建执行整体验收，默认限时
75 秒。该选项仅在宿主侧运行，与其他专项互斥，可追加 `--preset release`、
`--pic` 和 `--tsc-clock`。脚本通过 QEMU Monitor 注入 PS/2 键鼠，读取
1024×768 原始画面，逐字形核对管道输出、FAT32 移动复制后的内容、计数及提示符，
验证指针移动、点击、拖动、最小化、恢复、关闭、回收与重开。
还要用拼音输入两次 `你好`，按中文文件名保存和读回并核对字形。最后一次画面为
`build/<preset>/desktop-check.ppm`。
逐像素检查拼音翻页、键鼠选字、双格编辑、中文管道回显及焦点切换。
QEMU 支持 PNG 时另存 `desktop-clicked.png` 和 `desktop-pinyin.png`。
详见[窗口协议](../api/desktop.md)。打包前离线校验 `third_party/text` 的五项资源。
可用 `python tools/text_assets.py` 单独验证。定版来源及缓存重建见
[第三方说明](../../../THIRD_PARTY.md)。

使用 `python tools/scenectl.py smoke --keyboard --timeout 15` 执行输入自动验收。
脚本经 QMP 向无界面虚拟机注入 A、特殊序列、锁定键和小键盘按键，核对
IRQ1 语义事件、修饰键、指示灯确认和零丢失。

对应的指针验收命令是 `python tools/scenectl.py smoke --mouse --timeout 10`。
它通过 QEMU Monitor 发送相对移动，并要求 IRQ12 交付指针事件。两种输入自测都
不会永久改变普通交互构建；下一次 configure 会显式选择本次所需选项。

用 `python tools/scenectl.py smoke --mouse-explorer --timeout 15` 验证默认 ID 4 探测、
五键和双轴滚动。换用 `--mouse-wheel` 限定到 ID 3，`--mouse-basic` 跳过探测并要求
ID 0。三种模式先测试协商与解码边界，再分步注入事件。支持追加 `--pic`、
`--tsc-clock` 或 `--preset release`，与其他专项自测互斥。
`SCENEOS_MOUSE_PROTOCOL_SELF_TEST`、`SCENEOS_FORCE_BASIC_MOUSE` 和
`SCENEOS_FORCE_WHEEL_MOUSE` 默认关闭。普通启动按设备能力选择协议。
`--desktop` 还会经 QMP 注入滚轮和可用侧键，通过屏幕字形核对计数变化。

文本转换验收使用 `python tools/scenectl.py smoke --text-input --timeout 15`。
它先验证四种布局、死键和全量 UTF-8 标量，再逐组注入按键，要求文本为 `aAAa!b Z` 且队列
无丢失。可追加 `--pic`、`--tsc-clock` 或 `--preset release` 验证兼容/优化路径。
`--text-input` 与其他专项自测互斥；`SCENEOS_TEXT_INPUT_SELF_TEST` 默认 OFF。
输入注入按串口就绪标记推进，异常或等待失败会清理本次 QEMU。普通 `build` 或
`smoke` 会关闭所有自测开关；直接 `cmake --build` 保留当前缓存配置。详情见
[输入核心与 PS/2](input-and-ps2.md)。

线程验收使用 `python tools/scenectl.py smoke --threads --timeout 15`，三轮共
运行 96 个工作线程，覆盖轮转、寄存器、独立栈、扩缩容、分配失败回滚、退出和页面回收。保护页
验收使用 `python tools/scenectl.py smoke --thread-guard --timeout 15`，要求从
真实工作线程写入保护页后出现预期缺页异常。两者与其他专项自测互斥，支持
`--pic`、`--tsc-clock` 和 `--preset release`。`SCENEOS_THREAD_SELF_TEST` 与
`SCENEOS_THREAD_GUARD_SELF_TEST` 默认 OFF。调度器初始化时只有启动线程。
`--threads` 还检查三级加权调度、运行时调级、定时器进度、嵌套不可抢占区和
TSS RSP0 随线程切换及恢复。
详见[内核线程](kernel-threads.md)。

`python tools/scenectl.py smoke --thread-wait --timeout 15` 检查等待队列、超时、
取消和阻塞输入。脚本只在消费者 BLOCKED 后注入键盘、鼠标、滚轮和按键，要求通过
IRQ 唤醒并消费七个事件（含一个预先缓冲的合成事件）。随后单独检查扩容、失败回滚、
上限丢弃和空闲回收。支持 PIC/TSC/Release，
与其他专项互斥；`SCENEOS_THREAD_WAIT_SELF_TEST` 默认 OFF。它不启用抢占调度。

`python tools/scenectl.py smoke --thread-idle --timeout 15` 验证空闲等待、限时唤醒
和限量回调，以及软件定时器扩容失败、取消、抢占与回收。支持 PIC/TSC/Release，
`SCENEOS_THREAD_IDLE_SELF_TEST` 默认 OFF。
普通启动也进入空闲循环，首次观察到中断唤醒且 PIT 前进后打印
`BSP idle interrupt wakeup: verified`。显示由用户态桌面负责。

`python tools/scenectl.py smoke --thread-preempt --timeout 15` 验证可选的 PIT
工作线程抢占、忙线程加权轮转、延迟调度、超时、键盘 IRQ 与内存隔离。支持 PIC/TSC/Release，与其他专项
互斥。`SCENEOS_THREAD_PREEMPT_SELF_TEST` 默认 OFF，普通启动在运行用户程序前开启抢占。

`python tools/scenectl.py smoke --physical --timeout 20` 验证[启动保留区与连续页](../api/physical.md)、
碎片、耗尽及恢复。可叠加 PIC、TSC 和 Release，与其他专项互斥。
`SCENEOS_PHYSICAL_SELF_TEST` 默认关闭。

在 QEMU 上运行 `.\run.ps1 --cpus 4` 或 `python tools/scenectl.py run --cpus 4`
启动普通四核桌面。默认仍为单核。可选 1 到 8 个 CPU，PIC 回退只启用 BSP。
`--cpus` 也可与 smoke 组合，如 `python tools/scenectl.py smoke --cpus 4 --desktop`。
多核桌面额外检查参与刷新的 CPU 数。普通多核 smoke 默认每次启动限时 25 秒，
桌面仍为 75 秒。

多核桌面终端中运行 `cpu`、`cpu 1 cpu` 和 `cpu 1 calc 1+2`。
`python tools/scenectl.py smoke --process --cpus 4` 检查实际迁移和异常，
`python tools/scenectl.py smoke --shell --cpus 2` 检查绑定子进程和管道。

`python tools/scenectl.py smoke --smp` 单独验证[并发分配和跨核失效](early-exceptions-and-memory.md)、
跨核计时以及[线程调度、迁移、负载分配、定时器恢复和回收](kernel-threads.md)。
硬件虚拟化可用时加 `--accel whpx` 或 `--accel kvm`。
默认四核，至少双核，要求 APIC。支持 TSC 和 Release，与其他专项互斥。
`SCENEOS_SMP_SELF_TEST` 默认关闭。

`python tools/scenectl.py smoke --heap --timeout 20` 检查[内核堆](../api/heap.md)
跨页表回滚、尾页回收、非法释放、16 MiB 边界及 slab 跨页增长与空页归还。
文件及命令行专项在 init 回收后检查进程与文件缓存清空。可叠加 PIC、TSC 和
Release，与其他专项互斥。`SCENEOS_HEAP_SELF_TEST` 默认关闭。

`python tools/scenectl.py smoke --address-space --timeout 15` 检查独立页表、
调度、回收和跨页复制。支持 PIC、TSC 和 Release，专项互斥。
`SCENEOS_SPACE_SELF_TEST` 默认关闭。详见[地址空间](early-exceptions-and-memory.md)。

`python tools/scenectl.py smoke --ring3 --timeout 15` 运行两轮内置用户代码，
检查真实跨特权级切栈、PIT 返回、四种页故障和回收。可叠加 `--pic`、
`--tsc-clock`、`--preset release`，与其他专项互斥。`SCENEOS_RING3_SELF_TEST`
默认 OFF。普通构建不包含测试门和测试程序。详见 [Ring 3 专项](ring3.md)。

`python tools/scenectl.py smoke --process --timeout 15` 验证用户态抢占、
系统调用、等待、异常隔离与回收。可叠加 PIC、TSC 和 Release，专项互斥。
`SCENEOS_PROCESS_SELF_TEST` 默认关闭。详见[进程接口](../api/process.md)。

已启用硬件虚拟化的 Windows 可执行
`python tools/scenectl.py smoke --process --accel whpx --timeout 20`，
Linux 有 KVM 时改为 `--accel kvm`。硬件模式要求两轮都收到 DIVSD 的 #XM 和
LDMXCSR 的 #GP，不降级。默认 [TCG](https://github.com/qemu/qemu/blob/master/target/i386/tcg/fpu_helper.c) 软件模拟在本机
QEMU 11.0.50 未交付这两种异常。只有两轮都得到除零标志加正无穷，或都能读回
写入的保留位，才对对应项单独告警。其他偏差一律失败。硬件加速也可用于
`--programs`，验证真实用户代码的 TLS、保护页和父子进程。

`python tools/scenectl.py smoke --ipc --timeout 15` 运行用户进程间消息测试，
覆盖满队列等待、撤权、超时、跨页缓冲区和对端退出。支持 PIC、TSC 和 Release。
`--ipc --cpus 8` 检查每个核都直接收发消息，八个等待者全部唤醒，进程和线程槽位回收。
可用 `--ipc --cpus 4 --accel whpx` 或 `--accel kvm` 复测。
`SCENEOS_IPC_SELF_TEST` 默认关闭，与其他专项互斥。

启动后在 Terminal 执行 `pkg install /share/units2.spk`、`pkg run units 68 f c`，
应输出 20。用 `.\run.ps1 --package FILE` 将自制包带入只读 `/share/input.spk`。
`python tools/scenectl.py smoke --packages --timeout 75` 用独立盘两次启动，
核对[应用包与回滚](packages.md)、并列库和中断恢复。

普通启动从只读启动文件系统加载独立的 `/bin/init` 和 `/bin/echo`，随后运行桌面。
`python tools/scenectl.py smoke --programs --timeout 25` 额外验证错误映像、
匿名内存上限与故障、父子进程通信、异常退出和孤儿回收，支持 PIC、TSC 和 Release。
`SCENEOS_PROGRAM_SELF_TEST` 默认关闭，与其他专项互斥。详见[用户程序](user-programs.md)。

`python tools/scenectl.py smoke --block --timeout 15` 重建并挂载专用的
`build/<preset>/block-test.raw` 验证盘。此选项会覆盖该测试文件。支持 PIC、TSC
和 Release。`SCENEOS_BLOCK_SELF_TEST` 默认关闭，与其他专项互斥。详见[存储](../api/storage.md)。

普通 QEMU 运行在 `build/<preset>/data.raw` 首次创建 64 MiB FAT32 数据盘。
后续运行复用它。删除构建目录前请备份该文件。自动 smoke 使用独立的临时盘。
`--files` 和 `--shell` 每次启动默认限时 45 秒。收到 init 回收及空闲唤醒记录后即可检查全部断言。
`python tools/scenectl.py smoke --files --timeout 45` 使用专用的 `files-test.raw`
启动两次，每次限时 15 秒。用户程序验证描述符、目录增长与复用、删除、截断、追加、
继承和跨进程占用。每轮宿主另查目录树、点与双点、两份 FAT、文件内容、簇链交叉
和未回收的簇。首轮日志保存为 `files-first-boot.log`。专项默认关闭，支持 PIC、TSC 和 Release。
Dev 使用无日志旧盘，Release 使用带日志新盘。只在首轮核验通过后，在测试盘注入
未完成的四扇区更新和含 14 个簇的分批回收任务。次轮要求重放、恢复回收、日志清空和盘面复核。
`--files` 另查目录移入自身、在用祖先和暂存文件发布期间的跨进程竞争。
子进程以同名同大小文件替换原项，父进程用旧版本删除、改名和截断必须返回 -11，
读回仍为新内容。原地等长改写也使旧选择失效。
`--block` 另用内存盘覆盖目录写入失败、空间不足回滚、父目录损坏和双 FAT 不一致。
文件碎片测试强制簇序为 5、7、6，跨三簇只读一对 FAT 扇区，再读同簇不重读 FAT。
还验证缓存内第二个链接损坏、增长失败、经其他句柄截断重建和卷修订号耗尽。
移动、增长、删除、截断与建目录的每个写入或刷新点都模拟掉线并重挂。
还检查恢复中断、日志头和原扇区损坏、重复或越界 LBA、备份不符与暂时性写错。
这些测试中预期出现块设备错误日志，须同时看到恢复成功标记。
长名验收覆盖 255 个 UTF-16 单元、13 单元整段、跨记录代理对、两位数别名、
跨三段不连续目录簇复用，以及畸形记录拒绝。宿主按原始记录重组 UTF-16 和校验别名，
每轮验证 29 个目录或文件、18 个簇和两份 FAT。`--programs` 验证超长参数拒绝及
子进程收到完整的 16 项参数向量。
`python tools/scenectl.py smoke --block --slow-disk --timeout 20` 复验延迟写入。

运行 `.\run.ps1 --source .\example.c` 后，在 Terminal 运行
`cc /share/input.c /data/app.spk app 1`、`pkg install /data/app.spk` 和 `pkg run app`。
[机内自举](native-compiler.md)回归用 `python tools/scenectl.py smoke --toolchain --timeout 600`。
第一轮串口保存在 `toolchain-first-boot.log`。宿主用全部 7 个机内汇编目标重链接
`bin/scene-kernel-rebuilt.elf`，核对入口和 4 个装载段。第二轮用该内核和临时归档
运行机内生成的 Shell 和编译器，从原始目录重建静态编译器、Shell、`mkinit` 及 7 个汇编目标。
`user.sh` 共构建 23 个静态程序，另用 `utests.sh` 构建五种专项 `init` 和网络专项 `netd`。
检查替换表容量、代码重定位、中文目录中的复制、移动、重名保护与删除。
脚本还编译原版 `ranges.c`、`memory.c`、`utf8.c`、`framebuffer.c`、
`acpi.c`、`hpet.c`、`madt.c`、`irq.c`、按键状态、PS/2 控制器与两种协议及驱动、
串口、PIT、日志、控制台、TSC、单调时钟、本地定时器、定时队列、内存锁、物理页分配器、x86-64 页表、slab、内核堆、输入队列、文本输入、启动归档索引、ELF 加载器和私有内存区域，以及多核启动、并行分发、线程调度、上下文初始化、异常和中断分发、GDT 与 TSS、APIC 控制、PCI 配置与枚举、设备资源管理、块服务、ATA、virtio PCI 传输层、virtio-blk、AHCI、virtio-rng、virtio-net、e1000、网卡服务、HDA 驱动和音频混音器、xHCI、USB 输入服务、HID 解码、键盘布局、显示服务、virtio-gpu、VirGL、FAT 文件名、事务日志、FAT32、VFS、进程、IPC、请求、系统调用、程序管理、内核入口和 Limine 适配层，共 72 份。
按 `/share/sdk/kernel.rsp` 中的 79 个机内目标链接普通内核。核对 `limine.o` 的三个请求节与启动回调，
比较两个汇编目标改用归档输入时的内核。用稀疏回调表和空目标核对 128 项边界。同一批目标用于内存、UTF-8、
画面、ACPI、输入和计时测试。与 Clang 双向检查栈参数、结构按值传递和返回，检查原子操作后生成启动归档。
串口保存在 `toolchain-second-boot.log`，盘保存在 `toolchain-second-boot.raw`。
第三至四十轮用 LLD 将第二轮机内生成的 72 个 C 目标、7 个汇编目标与内核测试代码链接。
核对 `kernel/kernel-defines.txt` 和入口编译宏。普通启动使用 `kmain.o`，另有 17 个入口变体。
多核测试固定使用本地 APIC 调度，本地定时器专项从 PIT 调度开始，其他入口遵循 `--lapic-scheduler`。
PIC 抢占测试复用线程抢占入口，另配 PIC 中断目标。
查看 `toolchain-physical-boot.log`，核对保留区、对齐连续分配、碎片、耗尽和恢复。
`toolchain-address-space-boot.log` 检查共享分支、页表回滚、跨页复制及跨地址空间抢占。
从第二轮测试盘读取 `PTSPACE.O` 和 `PTPROG.O`，分别用于地址空间和程序测试。其余内核使用 `PAGING.O`。
`toolchain-threads-boot.log` 覆盖 96 个工作线程的运行和回收，`toolchain-thread-preempt-boot.log`
覆盖繁忙线程间的加权抢占、延迟抢占和输入唤醒。只有多核测试用 `THRSMP.O` 替换 `THREAD.O`，检查切栈前的远程唤醒。
查看 `toolchain-heap-boot.log`、`toolchain-thread-idle-boot.log` 和 `toolchain-smp-boot.log`，
分别核对 slab 回收、定时队列扩容和至少四核无 HPET 下的并发分配与抢占。
`toolchain-process-boot.log` 检查抢占后 x87、MMX、XMM、FS 和 GS 隔离。在支持 WHPX 的 Windows 上，
用 `python tools/scenectl.py smoke --toolchain --virtio-disk --accel whpx` 严格验证两轮 DIVSD 的 #XM 和
LDMXCSR 的 #GP。Linux 可换用 `--accel kvm`。该选项只加速进程测试和八核 APIC 邮箱测试，其他启动仍用 TCG。
默认 TCG 若两轮均出现已知的替代结果会告警，其他异常结果仍使验收失败。
另查 `toolchain-programs-boot.log`、`toolchain-thread-wait-boot.log` 和
`toolchain-text-input-boot.log`，核对归档容量和错误回滚、ELF 装载、TLS 保护页、匿名页隔离、输入队列唤醒与订阅、文本输入。
`toolchain-exception-boot.log` 检查断点向量 3 和 IST4，仅此轮使用 `IDTIST.O`。
`toolchain-page-fault-boot.log` 和 `toolchain-thread-guard-boot.log` 分别检查
`0xffffd00000000000` 和 `0xffffc10000000000` 上的内核写入故障。三轮均预期停在异常报告。
`toolchain-pic-boot.log` 使用 `INTSPIC.O` 强制 8259A PIC，核对 PIT 抢占与键盘中断唤醒。
查看 `toolchain-lapic-timer-boot.log`，核对八个 MADT 槽位、实际启用的 CPU 数、单次与周期投递、
待处理中断排空和 PIT 恢复。检查 `toolchain-pci-boot.log` 与 `toolchain-pci-ports-boot.log`，
分别通过 ECAM 和 CF8/CFC 对照 QMP 的功能和 BAR，检查 MSI-X 占用与恢复、xHCI 移除和重启。
`toolchain-block-ata-boot.log`、`toolchain-block-virtio-boot.log` 和 `toolchain-block-ahci-boot.log`
分别核对至少四核、双核和双核的慢速磁盘排队、取消、刷盘、回读和整盘字节。后两轮还注入 I/O 错误。
PCI 与块设备专项分别使用 `PCITEST.O` 和 `BLKTEST.O`，普通内核保留 `PCICFG.O` 和 `BLOCK.O`。
另查 `toolchain-block-virtio-pic-boot.log` 和 `toolchain-block-ahci-pic-boot.log`。
两轮组合 `BLKTEST.O` 与 `INTSPIC.O`，强制 CF8/CFC，检查 CPU 掩码为 1、完成中断数为 0，
并按相同规则核对故障恢复与整盘字节。
查看 `toolchain-network-virtio-boot.log`、`toolchain-network-e1000-boot.log` 及对应的
`-pic-boot.log`。网络专项另加 `/bin/net_test`，使用隔离以太网对端。四核 virtio-net 应收到 MSI-X，
e1000 和 PIC 下的两种网卡应轮询。核对 virtio-rng 短读、DHCP、DNS、TCP 重传、FAT32 文件及 DMA 回收。
查看 `toolchain-audio-boot.log` 与 `toolchain-audio-pic-boot.log`。两轮用 `AUDTEST.O`、
`/bin/audio_test` 和 WAV 样本。至少四核的 MSI 启动应收到至少 30 次完成中断，PIC 轮询应为零。
两轮均须有至少 20 个并发混音周期。保留 `toolchain-audio.wav` 和 `toolchain-audio-pic.wav`
供复核，比较限幅、增益和两种重采样输出的帧数、左右声道和顺序。
查看 `toolchain-usb-pic-boot.log`。关闭 i8042，在 CF8/CFC 与 PIC 下用 USB 键盘和相对鼠标，
检查锁定灯、键盘与鼠标分别移除再接入、三次上线中断数均为零。普通 USB 桌面使用绝对指针，
每次重接后 MSI-X 计数都须增加。
查看 `toolchain-gpu-pic-boot.log`。第 33 轮用 PIC 和 PS/2，二维显示与复位后的完成中断都应为零。
第 34、35 轮查看 `toolchain-files-first-boot.log` 和 `toolchain-files-boot.log`。
两轮在同一专用盘上检查文件、Unicode 名称和目录操作，轮间注入未完成的簇释放。
第二轮须恢复 4 个扇区、释放剩余 14 个簇并核对两份 FAT。第 36 轮查看
`toolchain-shell-boot.log`，检查重定向、管道 EOF、共享偏移及回收。
文件和管道读写、归档读取的掩码须覆盖所有上线 CPU，至少两个。
第 37、38 轮查看 `toolchain-ipc-boot.log` 和 `toolchain-ipc-pic-boot.log`。八核收发掩码应为 255，
PIC 且无 HPET 时为 1，时钟回退到 TSC。两轮均检查八个阻塞发送者的顺序与接收端退出。
第 39、40 轮查看 `toolchain-packages-first-boot.log` 和 `toolchain-packages-boot.log`。
第一次验证安装、升级拒绝和运行库绑定。第二次恢复版本切换时中断的两个扇区，核对历史、回滚和两份 FAT。
第四十一至四十七轮用同一份 `bin/scene-kernel-native.elf` 和 `bin/initramfs-native.cpio`，
检查 APIC、PCI ECAM、中断注册、单调时钟推进和上线 CPU 数。先移除 HPET 核对 TSC 回退，
再恢复 HPET，两次都验收 COM1。分别接入两种网卡，检查受限网络上的 DHCP 和回环 TCP。
随后依次验收带 Counter 的 PS/2 桌面、USB 桌面与带 MSI-X 的二维 virtio-gpu。
对应日志为 `toolchain-tsc-boot.log`、`toolchain-serial-boot.log`、`toolchain-serial-virtio-boot.log`、
`toolchain-serial-e1000-boot.log`、`toolchain-ps2-boot.log`、`toolchain-usb-boot.log`，
以及 `toolchain-gpu-boot.log`。
在具备 OpenGL 的环境给 `--toolchain` 追加 `--toolchain-virgl`，再查 `toolchain-virgl-boot.log` 和
`toolchain-virgl-loss-boot.log`。USB 轮在设备复位前后各验证一次深度遮挡。PS/2 轮断开渲染器，
检查固件回退、焦点与应用可用性。两轮都检查 11 层合成和八窗口预览。
`serial.log` 是最后一次启动的串口。手动体验可用
在项目目录运行 `python tools/scenectl.py run --kernel-sdk`，确保输出路径空闲。
在终端依次执行 `sh -e < /share/sdk/kernel.sh`、`sh -e < /share/sdk/user.sh`
和 [`mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map`](user-programs.md)。
`/data/kernel.elf` 与 `/data/boot.cpi` 是新生成的内核与运行归档，当前启动介质保持原样。

普通终端运行 `abi` 查看本机版本，`abi 51` 显示 `implemented`（退出 0），
`abi 127` 显示 `absent`（退出 1），无效调用号退出 2。
`python tools/scenectl.py smoke --shell --timeout 45` 验证[历史程序和 ABI](../project/compatibility-policy.md)、动态链接与 TLS、用户态 Shell、命令流、
三段管道、FAT32 重定向、二进制复制、移动和重名保护。专项互斥，支持 PIC、TSC 和 Release。详见[用户程序](user-programs.md)。

`python tools/scenectl.py smoke --clock-check --timeout 10` 验证 CPUID 频率
解析和诊断边界；追加 `--tsc-clock` 可验证 TSC 回退与自测共存。日志中的真实
CPU 诊断与人工输入的边界用例分开报告，详见[中断与时间](interrupts-and-time.md)。

使用 `.\run.ps1 --lapic-scheduler` 启动本地定时调度，也可组合
`--cpus 4`。configure、build、image、run 和 smoke 均支持该开关。
`SCENEOS_USE_LAPIC_SCHEDULER` 默认关闭。串口 `Scheduler timer: Local APIC`
表示已选择本地定时器，PIC 回退则显示 PIT。用 `smoke --thread-preempt
--lapic-scheduler` 验证工作线程，用 `smoke --desktop --lapic-scheduler` 验证桌面。

本地定时器专项另行验证屏蔽 IRQ0 后的调度、唤醒和恢复 IRQ0 后的故障接管。

```powershell
python tools/scenectl.py smoke --lapic-timer --timeout 10
python tools/scenectl.py smoke --lapic-timer --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --pic --timeout 10
python tools/scenectl.py smoke --preset release --lapic-timer --timeout 10
python tools/scenectl.py smoke --keyboard --pic --timeout 15
python tools/scenectl.py smoke --mouse --pic --timeout 10
```

第一条使用 HPET 校准；`--tsc-clock` 改用 PIT 校准并保留 TSC 单调时钟。
`--pic` 强制走 8259A 路径，此时本地定时器应报告不可用，PIT/输入仍应正常。
该参数可与输入或时钟模式组合；`--lapic-timer` 与其他专项自测互斥。
`SCENEOS_LOCAL_TIMER_SELF_TEST` 和 `SCENEOS_FORCE_PIC` 默认均为 OFF；scenectl
每次配置都显式设置全部自测/强制开关。测试后运行普通 `build` 或 `smoke` 即恢复
默认配置，直接 `cmake --build` 则沿用缓存选项。任何模式出现 `[PANIC]` 都使
smoke 失败。CI 配置覆盖本地定时器的 HPET/PIT、PIC 回退和输入兼容路径。
