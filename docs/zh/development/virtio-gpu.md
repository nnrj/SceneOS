# virtio-gpu 显示与 VirGL 渲染

普通启动沿用固件帧缓冲。用 `.\run.ps1 --virtio-gpu` 启动 QEMU，或加
`--usb --cpus 4 --virtio-disk`。在终端输入 `lspci`，检查
`0000:00:08.0 1af4:1050 038000 virtio-gpu`，再试 `echo hello | upper`、
移动指针、拖窗和点击计数器。串口的 `virtio-gpu: first present` 表示设备已经
完成桌面提交。仅看到 PCI 清单中的设备无法判断桌面是否在用它。

## 二维输出的选择与传输

- 脚本移除默认 VGA 并添加一个非 VGA 的 `virtio-gpu-pci`。镜像里的
  `video=virtio` 请求探测。手动使用镜像时需自己提供兼容设备。显式
  `console` 优先，已有固件帧缓冲时也不探测显示 BAR。无可用输出则启动串口。
- [PCI 资源层](../api/pci.md)只对这个精确的设备和启动条件允许独占。
  内核完成时钟、PCI、线程及 CPU 初始化后启动设备，确定有屏时才启用键鼠。
  设备使用现代 PCI 传输、直接 DMA、两个分离式队列，优先等 MSI-X，兼容轮询。
- 依据 [Virtio 1.2 第 5.7 节](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)，
  读取输出信息，给输出 0 创建并绑定 B8G8R8X8 资源。启动时接受
  640×480 至 1920×1080 范围内的首选宽高，其余使用 1024×768。宿主变更
  在后续刷新时确认，保持来宾桌面尺寸。控制页和像素页使用单独的内核 DMA
  分配。应用通过原有 [PRESENT](../api/desktop.md) 提交，不接触物理地址。
- 桌面合成后，所有行复制任务结束，BSP 才按目标行距和偏移传输脏矩形并刷新。
  控制队列每次只允许一条命令，检查完成长度、描述符、响应类型和对应的栅栏编号。
  每条命令最多等待两秒。指针由用户态绘制，光标队列留空。
- 一次刷新失败后尝试一次设备复位。确认停止且关闭总线主控后才重置控制页，
  恢复协商特性、队列、中断路由及相同尺寸的资源，保留像素并重传整屏。
  失败则撤销显示，桌面退出，由原 `init` 切换到[新的串口输入端点](../api/storage.md)。
  旧窗口状态无法在串口恢复。若无法确认设备停机，保留 DMA 和 PCI 资源直到重启。

## 二维输出自动验收

```powershell
python tools/scenectl.py smoke --virtio-gpu --desktop --usb --cpus 4 --lapic-scheduler --virtio-disk --timeout 100
python tools/scenectl.py smoke --preset release --virtio-gpu --desktop --pic --pci-ports --tsc-clock --timeout 100
python tools/scenectl.py smoke --virtio-gpu --headless
python tools/scenectl.py smoke --headless --gpu-fallback memory
python tools/scenectl.py smoke --desktop --gpu-fallback firmware
python tools/scenectl.py smoke --desktop --gpu-fallback loss
```

1. 前两项通过 QMP 核对唯一显示控制器，实际读回屏幕像素。计数器加一后，
   用 [QTest](https://www.qemu.org/docs/master/devel/testing/qtest.html) 暂停来宾期间
   写设备状态寄存器复位。校验恢复前后的中断计数、终端字形、计数器、指针新旧位置，
   以及后续输入、窗口和中文文件操作。设备寄存器布局参见
   [QEMU 现代 PCI 实现](https://github.com/qemu/qemu/blob/master/hw/virtio/virtio-pci.c)。
2. 无设备、设备显存仅 1 MiB 两项均须通过完整 COM1 测试。后者还检查设备返回
   `0x1201`，释放所有权，堆字节、页表和空闲物理页均回到探测前的值。
3. VGA 和非 VGA 双显卡共存时保留固件画面，照常验证桌面像素及键鼠。
4. `loss` 在桌面就绪后关闭该虚拟端点的内存解码和主控，触发刷新。
   要求记录资源隔离，保留同一个 `init`，在串口运行命令、读写磁盘和重启 Shell。
   所有故障注入只作用于一次性测试虚拟机，使用正常构建。

二维输出使用 [QEMU 的二维后端](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html)。

## VirGL 离屏渲染

用 `.\run.ps1 --virgl` 启动，可加 `--usb --cpus 4`。按 F1、上、回车打开设置，
选择 125% 或 150%，应用后移动鼠标、拖窗并运行命令。1024×768 下，串口的
`VirGL rendered logical width` 在三个比例下均保持 1024，桌面直接提交物理像素。
`--virgl --programs` 另以 819、682 的逻辑宽度验证原有 PRESENT_SCALED 和
COMPOSE 接口的边缘采样。只出现 GLSL 版本说明完成了能力查询。

- 保留标准 VGA，在槽位 8 添加 `virtio-gpu-gl-pci`。仅当 `video=virgl`、
  VGA BAR0 与固件帧缓冲地址匹配、位序为 BGRX 且尺寸不超过 1920×1080 时尝试。
  驱动要求 VIRGL 特性、308 字节的 v1 能力集、GLSL 至少 130、三角形和
  RGBA8 采样及渲染支持。初始化失败仍可使用原来的 VGA。
- 按 [VirGL 命令格式](https://android.googlesource.com/platform/external/virglrenderer/+/68429e8e1106d0861d9f9f180583bd8381b8bf96/src/virgl_protocol.h) 创建独立上下文、两个纹理和一个顶点缓冲。
  内核构建固定的 [TGSI 着色器](https://docs.mesa3d.org/gallium/tgsi.html)，应用无法提交命令流或指定设备资源。
  桌面通过 [COMPOSE](../api/desktop.md) 提交裁好的图层，PRESENT 和
  PRESENT_SCALED 仍可提交已合成的矩形。
  上传源纹理的变更区域，以裁剪矩形限制三角形覆盖范围，片元着色器按整数坐标取样，
  使缩放边缘、局部更新和指针命中使用同一映射。
- [QEMU 的 VirGL 命令处理](https://github.com/qemu/qemu/blob/master/hw/display/virtio-gpu-virgl.c)涉及异步完成。每次只发一条命令，
  分别等待上传、绘制、读回的栅栏。源和目标使用不同的 DMA 区域，预先改写读回区
  两个对角像素及每层一个采样点并核对结果，成功才按固件行距复制到 VGA。
  抽检仅覆盖部分像素。
  单条命令超时为两秒，失败时重建一次上下文并重放受影响区域。若仍失败则停用渲染器，
  无法确认复位时隔离 DMA。桌面从用户态原图重新提交，显示与输入授权不变。
- Windows 需要带 VirGL、EGL 和 OpenGL 后端的 QEMU 以及 Python Tk。
  启动器只给 QEMU 子进程设置 [ANGLE 后端](https://chromium.googlesource.com/angle/angle/+/refs/heads/main/src/libANGLE/Display.cpp) `ANGLE_DEFAULT_PLATFORM=gl`，
  通过 [QMP 传递本机连接](https://github.com/qemu/qemu/blob/master/qapi/misc.json)，用 [RFB 3.8](https://www.rfc-editor.org/rfc/rfc6143.html) 显示 VGA 和传递键鼠。
  不开放 VNC 监听端口，不接入宿主剪贴板。关闭窗口会结束本次虚拟机。
  串口写入 `build/<preset>/virgl.log`。本机 QEMU 11.0.50 在启动时仍输出两条
  ANGLE `texImage2D 0x00000501` 诊断，需结合实际画面、串口和测试结果判断。
- Linux 交互使用 GTK GL。自动验收默认使用 EGL，在没有渲染节点的 CI 中使用
  `SCENEOS_VIRGL_DISPLAY=sdl`、`LIBGL_ALWAYS_SOFTWARE=1` 和 `xvfb-run -a`。

```powershell
python tools/scenectl.py smoke --virgl --desktop --usb --cpus 4 --lapic-scheduler --virtio-disk
python tools/scenectl.py smoke --virgl --settings
python tools/scenectl.py smoke --preset release --virgl --settings --usb --gpu-fallback loss
python tools/scenectl.py smoke --preset release --virgl --desktop --gpu-fallback loss
python tools/scenectl.py smoke --virgl --windows --usb --cpus 4 --lapic-scheduler
python tools/scenectl.py smoke --preset release --virgl --windows --gpu-fallback loss
python tools/scenectl.py smoke --virgl --programs
```

每次启动默认限时 240 秒。检查两块显示控制器、真实图像和串口状态。
Windows 的 `--desktop` 还核对本机窗口
通道的图像、按键及指针回显。默认在计数器加一或首次保存 150% 设置后复位第二块设备，
要求重建一次并继续操作。`loss` 改为关闭第二块设备的内存解码和主控，要求桌面不重启，
软件路径仍能处理后续命令。`--settings` 第二次启动验证保存结果和外部修改冲突。

COMPOSE 按从底到顶的顺序绘制背景、带装饰的透明窗口、桌面控件和指针。
等待前一层绘制栅栏后复用源纹理，按 [Gallium 的混合因子](https://dri.freedesktop.org/doxygen/gallium/p__defines_8h.html)
做非预乘透明度混合。目标纹理留在显卡上，整批只读回一次损坏区域。
移动指针时重画旧位置和新位置。授权审查页独立使用不透明全屏图像。

`--windows` 核验终端露出的区域、计算器阴影和不透明客户区，检查八个客户端及
十一层合成。复位或断开渲染器后验证焦点切换、进程回收和重新打开终端运行命令。
`--programs` 覆盖无效图层列表、第二层源页故障及后续正常帧。读回和 VGA 复制有额外开销。
尚未测得相对软件路径的性能收益。

## F6 透视窗口切换

使用 `.\run.ps1 --virgl`。按 F6 进入，左右键、Tab、Shift+Tab、再次按 F6 或滚轮
切换预览。回车激活当前选择，点击可见部分直接激活，Esc 或点击背景取消。
最小化的窗口也按最近一次提交的画面显示。切换期间按键不会发给客户程序。
输入缺口、权限审查或所列进程失效时取消预览。日常使用的 Alt+Tab 和 F7 预览也支持软件显示。

- [PROJECT](../api/desktop.md) 首次使用时创建 Z16 深度目标。兼容只在采样表中
  报告该格式的设备。绘制小的近处平面，再画较大的远处平面，读回重叠和外侧两点核对颜色。
  失败时重建普通管线并禁用投影。设备复位后重新创建并验证深度目标。
- 每个直立窗口由两个三角形构成。裁剪坐标为 (x, y, d−1024, d)。内核只用整数
  编码顶点，显卡做透视除法、纹理插值和深度比较。桌面先提交居中窗口，再依次提交
  两侧窗口。在物理像素中心反算投影位置，按深度从近到远选取。首尾两层分别是底图和指针。
- `--virgl --windows` 检查重叠窗口的像素和点击、键鼠选择、取消、最小化恢复，
  并在八个窗口同时预览时复位设备。加 `--gpu-fallback loss` 验证断开后返回原焦点。
  `--virgl --programs` 覆盖无效几何和末层地址故障。保留直接输出、多显示器、
  自由视角、立体显示、跟踪、真机和 VR Shell。
