# virtio-gpu 二维显示

普通启动沿用固件帧缓冲。用 `.\run.ps1 --virtio-gpu` 启动 QEMU，或加
`--usb --cpus 4 --virtio-disk`。在终端输入 `lspci`，检查
`0000:00:08.0 1af4:1050 038000 virtio-gpu`，再试 `echo hello | upper`、
移动指针、拖窗和点击计数器。串口的 `virtio-gpu: first present` 表示设备已经
完成桌面提交。仅看到 PCI 清单中的设备无法判断桌面是否在用它。

## 选择与传输

- 脚本移除默认 VGA 并添加一个非 VGA 的 `virtio-gpu-pci`。镜像里的
  `video=virtio` 请求探测。手动使用镜像时需自己提供兼容设备。显式
  `console` 优先，已有固件帧缓冲时也不探测显示 BAR。无可用输出则启动串口。
- [PCI 资源层](../api/pci.md)只对这个精确的设备和启动条件允许独占。
  内核完成时钟、PCI、线程及 CPU 初始化后启动设备，确定有屏时才启用键鼠。
  设备使用现代 PCI 传输、直接 DMA、两个分离式队列，优先等 MSI-X，兼容轮询。
- 依据 [Virtio 1.2 第 5.7 节](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)，
  读取输出信息，给输出 0 创建并绑定 B8G8R8X8 资源。启动时接受
  640×480 至 1280×800 范围内的首选宽高，其余使用 1024×768。宿主变更
  在后续刷新时确认，保持来宾桌面尺寸。控制页和像素页使用单独的内核 DMA
  分配。应用通过原有 [PRESENT](../api/desktop.md) 提交，不接触物理地址。
- 桌面合成后，所有行复制任务结束，BSP 才按目标行距和偏移传输脏矩形并刷新。
  控制队列每次只允许一条命令，检查完成长度、描述符、响应类型和对应的栅栏编号。
  每条命令最多等待两秒。指针由用户态绘制，光标队列留空。
- 一次刷新失败后尝试一次设备复位。确认停止且关闭总线主控后才重置控制页，
  恢复协商特性、队列、中断路由及相同尺寸的资源，保留像素并重传整屏。
  失败则撤销显示，桌面退出，由原 `init` 切换到[新的串口输入端点](../api/storage.md)。
  旧窗口状态无法在串口恢复。若无法确认设备停机，保留 DMA 和 PCI 资源直到重启。

## 自动验收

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

此阶段使用 [QEMU 的二维后端](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html)。
真实 GPU 加速、三维合成、VR Shell、多输出及真机验证仍待实现或验收。
