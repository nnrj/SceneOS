# 启动协议契约

独立词 `input=usb` 在图形启动时跳过 PS/2，选择 [xHCI 输入](usb.md)。串口模式优先。

独立词 `net=virtio` 或 `net=e1000` 选择[网卡与网络服务](network.md)。两个词同时出现、未选或没有匹配设备时保持离线。

独立词 `audio=hda` 在图形和串口启动时启用 [HDA 输出](audio.md)，失败时仍可启动。

独立词 `disk=virtio` 或 `disk=ahci` 选择[数据控制器](storage.md)，缺省仍使用 ATA。
两者同时出现或目标盘不可用时只挂载启动归档。

适配层另保留至多 256 个合并后的非 RESERVED 半开区间，独立于物理分配器的可用区列表。
`scene_boot_firmware_span` 要求读区间连续覆盖在 ACPI_RECLAIMABLE、ACPI_NVS 或
RESERVED_MAPPED 内，且 HHDM 加法不溢出。`scene_boot_device_span` 排除与保留的区间重叠。
范围表不完整时两者均失败。独立命令行词 `pci=ports` 强制[端口配置访问](pci.md)。

SceneOS 当前通过 Limine protocol base revision 6 启动。内核请求：

- bootloader 名称和版本；
- 可选内核命令行
- HHDM 偏移；
- ACPI RSDP；
- 内存映射；
- 首个 framebuffer；
- 可选的 [MP 处理器列表与入口](cpu.md)；
- 单个只读启动文件系统模块。

普通启动需要支持的 Limine base revision 和可用的启动文件系统。模块由启动适配层
转换为 `initramfs` 和 `initramfs_size`，生命周期覆盖整个内核运行期。framebuffer 和 RSDP 可选。
framebuffer 缺失时缺省进入串口模式。RSDP 缺失或校验失败时不能
启用 APIC 路径，将保留 8259A 兼容路径。内存映射中的 `USABLE` 区域由物理页
分配器按区域接管。

[Limine 配置](https://github.com/Limine-Bootloader/Limine/blob/trunk/CONFIG.md)的
`cmdline` 按空格或制表符分词，独立小写 `console` 请求串口。缺省尝试桌面，
需要至少 640×480 的 32 位帧缓冲，三个不重叠的 8 位颜色通道，每边至多
4096 像素，行距须覆盖整行且不超过 65536 字节。不满足时自动转入串口模式。
在该模式下 `/bin/init` 的第二个参数为 `console`，COM1 不可用时为 `idle`。

独立词 `video=virtio` 在没有固件帧缓冲且未指定 `console` 时请求
[virtio-gpu](../development/virtio-gpu.md)。此时延后输入初始化，直到
PCI 驱动报告显示已就绪。无设备或配置失败则保留串口回退。

`video=virgl` 在 QEMU 标准 VGA 帧缓冲可用时请求独立的离屏渲染设备。
初始化失败则保留固件显示。启动工具使两种视频选项互斥，手工同时指定时
以 `video=virtio` 为准。`console` 禁用两条显卡路径。

启动适配层按 [Limine MP 协议](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md#mp-multiprocessor-feature)
将 BSP 放在槽 0，再收集最多七个 xAPIC 辅助处理器。启动令牌只由适配层解引用。
先写入索引，再以 release 顺序原子发布入口。无 MP 响应或使用 PIC 时只运行 BSP。
按 APIC ID 取 MP 列表与 MADT 中已启用处理器的交集，跳过缺失或禁用的 AP 并压紧内核索引。
固件 UID、APIC ID 和内核索引分别维护，表的顺序可以不同。

链接入口为 `kmain`，内核链接到 `0xffffffff80000000`。Limine 请求放在独立
只读 PT_LOAD 段；代码、只读数据和可写数据使用不同权限段。

启动适配器必须把第三方协议结构转换为 SceneOS 自有结构。除启动模块外，
内核代码不得直接依赖 `limine.h`，以便以后升级协议或增加其他启动方式。
