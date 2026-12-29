# 固件表和 PCI

普通启动在终端输入 `lspci`，串口模式同样可用。示例
`0000:00:1f.2 8086:2922 010601 SATA AHCI` 的三列数字分别是段及总线设备功能号、
厂商及设备 ID、类及子类和编程接口。以本次启动的固件分配为准。

## 路径

1. 启动适配层按 [Limine 协议](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md)
   保存 HHDM 范围。共享 ACPI 查询先核对整个读区间，依次验证 RSDP、根表和目标表。
   限制 RSDP 至 4 KiB、SDT 至 1 MiB。校验和与长度见
   [ACPI 第 5 章](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html)。
2. `arch/x86_64/pci.c` 校验 MCFG 版本 1、条目长度、保留位、地址宽度、1 MiB 对齐、
   总线范围、同段重叠和物理别名。最多 32 个窗口。[MCFG 基址](https://docs.kernel.org/PCI/acpi-info.html)
   始终对应总线 0。对段内绝对总线号左移 20 位，设备号左移 15 位，功能号左移 12 位，
   相加得到物理页。临时映射到 `0xffffe00000003000`，内核只读、NX、UC。
3. 表缺失、不可用或命令行带 `pci=ports` 时探测段 0 的 CF8/CFC 机制 1。
   两条路径共用[配置空间解码](https://wiki.osdev.org/PCI)和清单构造。遍历每个可用总线的
   32 个插槽，功能 0 声明多功能时才读 1–7。按窗口遍历能涵盖多个根，且不会在错误的桥链中循环。
4. 每个物理页容纳 28 条记录，扫描全部成功后发布。读取配置时不改命令位，
   不写 BAR、不启用 MSI、不重编号。参见[接口](../api/pci.md)。

## 验收

```powershell
python tools/scenectl.py smoke --pci --cpus 4 --lapic-scheduler --timeout 35
python tools/scenectl.py smoke --preset release --pci --pci-ports --pic --tsc-clock --timeout 35
python tools/scenectl.py smoke --shell --timeout 45
python tools/scenectl.py smoke --console
```

`--pci` 使用私有 QMP 管道，等待桌面及空闲唤醒。追加两座同槽 PCIe 桥、桥后 xHCI
与 virtio 设备、64 位 BAR 和三个完整的八功能插槽。逐项对照
[QEMU query-pci](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-QMP-query-pci)
的地址全集、ID、类和子类、桥总线号、已解码的非零 BAR 地址、类型与预取属性。
必须覆盖第二页和 4 GiB 以上地址。内核同时检查越界表、校验和、缺口、重叠窗口、
错误能力链、设备页权限、每核并发读回以及未泄漏页框与页表。普通构建不含这些内核测试。
`--shell` 检查 ABI 和管道，`--console` 在普通镜像检查命令输出。

## 资源与驱动验收

`--pci` 在清单对照之外，用专用测试端点检查独占申请、BAR 长度、越界和重复映射、
连续 DMA 页、过期代号及解绑后的寄存器和内存恢复。桥后 xHCI 用于验证 MSI-X 表保护，
APIC 下检查向量注册、重复绑定拒绝与还原。再用桥后的全速键盘检查 [xHCI 回绕与复位](usb.md)。

```powershell
.\run.ps1 --virtio-disk
python tools/scenectl.py smoke --block --virtio-disk --slow-disk --cpus 2 --timeout 30
python tools/scenectl.py smoke --preset release --block --virtio-disk --pci-ports --pic --tsc-clock --timeout 20
python tools/scenectl.py smoke --files --virtio-disk --cpus 8 --lapic-scheduler --timeout 45
python tools/scenectl.py smoke --preset release --file-manager --virtio-disk
```

普通启动仍用 ATA。显式选择 `--virtio-disk` 时，QEMU 把同一份项目数据盘作为
仅现代接口的 virtio-blk 设备，Limine 传入 `disk=virtio`。镜像命令也可写入该参数。
目录启动用与固件配套的变量模板和临时快照，避免 OVMF 在 FAT 目录创建 NvVars。
QEMU 自带的 x86-64 配置配对
[edk2-i386-vars.fd](https://github.com/qemu/qemu/blob/master/pc-bios/descriptors/60-edk2-x86_64.json)。
仅在副本上测试。虚拟机间不可并发写同一盘。

`--block --virtio-disk` 只重建构建目录中的 `block-test.raw` 和 `block-readonly.raw`。
在只读盘第 71 扇区通过 [blkdebug](https://www.qemu.org/docs/master/devel/testing/blkdebug.html)
注入 EIO，验证错误返回、未覆盖调用方缓冲、相邻扇区读取、写保护、解绑、按序列号筛盘和无泄漏。
可写盘使用两个工作线程，核对标记、边界、缓存刷新、队列复用、中断计数和整盘字节。
`--block` 还要求每个在线核实际提交读取。`--slow-disk` 要求写入未完成时其他线程可运行，
取消等待不会提前释放缓冲区。独立顺序测试覆盖批次、刷新、部分失败和后续请求。
`--files` 在两次启动间注入日志中断，宿主独立核对文件、簇与 FAT 镜像。
图形测试通过 Files 操作同一套 VFS 接口。详细契约见[存储](../api/storage.md)。

仍需覆盖 IOMMU、热插拔、PCIe 扩展能力、ACPI AML 和实机兼容性。

## 独立 SATA 数据盘

```powershell
.\run.ps1 --ahci-disk
python tools/scenectl.py smoke --block --ahci-disk --slow-disk --cpus 4 --lapic-scheduler --timeout 30
python tools/scenectl.py smoke --preset release --block --ahci-disk --pic --pci-ports --tsc-clock --timeout 25
python tools/scenectl.py smoke --preset release --files --ahci-disk --cpus 8 --lapic-scheduler --timeout 45
python tools/scenectl.py smoke --file-manager --ahci-disk --usb
```

选择 `--ahci-disk` 后，通过 `disk=ahci` 接管 Q35 上独立的 ICH9 控制器
`0000:00:06.0` 的端口 0。启动介质所在的 `00:1f.2` 不参与。与 `--virtio-disk`
互斥。`run` 三种控制器共用同一项目数据盘，请勿同时挂载。`smoke` 用独立测试盘。

块回归要求错序列号探测后堆、页表和物理页计数恢复，在扇区 71 注入读错误、
扇区 72 注入一次写错误。两次都须返回错误并重置、重新识别同一盘。
读错误须保留调用方数据，写错误不能重放。再由工作线程进行读写与刷新，
核对 MSI 计数、轮询回退、取消等待和解绑。主机逐字节检查整盘。
文件回归要求重启恢复，Files 使用相同的块队列操作 FAT32。

[AHCI 1.3.1](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/serial-ata-ahci-spec-rev1-3-1.pdf) ·
[ATA commands](https://github.com/torvalds/linux/blob/master/include/linux/ata.h) ·
[QEMU ICH9](https://github.com/qemu/qemu/blob/master/hw/ide/ich.c) ·
[QEMU AHCI](https://github.com/qemu/qemu/blob/master/hw/ide/ahci.c) ·
[QEMU IDENTIFY](https://github.com/qemu/qemu/blob/master/hw/ide/core.c)
