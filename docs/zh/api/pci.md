# PCI 枚举与配置读取

内核接口见 `kernel/include/scene/pci.h`。启动时 BSP 按固件公布的范围扫描，
AP 启动前一次性发布结果。块设备可在枚举后单独申请资源。

| 接口 | 约定 |
| --- | --- |
| `scene_pci_init(boot)` | 仅启动调用一次。配置路径不可用、页分配或映射失败时返回 false，释放暂存页，不发布残缺清单 |
| `scene_pci_count()` / `scene_pci_at(i)` | 按 MCFG 条目、总线、设备号、功能号排序。下标从零开始，越界返回空指针。指针在本次启动中保持有效 |
| `scene_pci_find(class_code, subclass, interface, i)` | 精确匹配 3 个字节，返回第 i 个匹配，找不到返回空指针 |
| `scene_pci_ecam(address)` | 当前可用 ECAM 窗口是否覆盖此地址。不能据此判定设备存在 |
| `scene_pci_read32(f, offset, out)` | 只接受清单原指针和非空的内核输出。偏移按 4 字节对齐，ECAM 上限 4092，端口路径上限 252。失败保持输出，成功表示已执行读操作，设备返回的全 1 也可能是有效结果 |

读操作限普通内核上下文，可从同步 AP 任务调用。不得在中断或异常中调用。
选择寄存器、临时映射与解除映射在同一内存锁内完成。端口读在本地关中断期间保存并恢复 CF8。
配置读取用于有依据的驱动访问，不允许用户传任意寄存器偏移。

`scene_pci_function` 保存标识、命令与状态快照、类、修订、原始头类型、INTx 线与引脚。
桥的总线号为主、次、从属。普通头解码 6 个 BAR，桥头解码 2 个。64 位 BAR 占两项，
地址放在首项，后一项为空。零地址可能尚未分配。未测量大小，驱动不能凭地址推测可访问长度。
`msi`、`msix`、`express` 为标准能力列表中的字节偏移，零表示未识别。
`malformed_caps` 或 `malformed_bars` 表示解析遇到错误，禁止据此启用资源。

## 设备驱动

`scene/pci_driver.h` 供 BSP 普通内核工作使用，要求中断开启。驱动须先按厂商、设备和类
选择可接管的静止端点。每个端点只有一个所有者，调用方负责串行化同一驱动的访问与退出。

| 接口 | 约定 |
| --- | --- |
| `scene_pci_claim(f)` | 只接受已识别的普通端点，拒绝桥、布局错误、已有所有者和活动的 MSI 或 MSI-X。显示类在无串口请求时仅允许 [1af4:1050、038000](../development/virtio-gpu.md)。要求 `video=virtio` 且无固件显示，或 `video=virgl` 且固件帧缓冲匹配已启用内存解码的 `1234:1111` VGA BAR0。不探测 VGA BAR 大小。成功返回本次启动唯一非零句柄 |
| `scene_pci_bar_size(h, i)` | 已核验的内存 BAR 字节数。无效、I/O 或 64 位 BAR 的第二项返回零 |
| `scene_pci_region(h, i, offset, length)` | 取得内核 RW、NX、UC 的非空 MMIO 区间。禁止越界、别名和 MSI-X 表或等待位图重叠。同一所有者可复用完全覆盖请求的页映射，部分重叠失败 |
| `scene_pci_dma_allocate(h, pages, align, out)` | 传入全零记录。以页数指定长度和二次幂对齐。返回已清零连续页的 HHDM 指针、总线地址、长度和代号 |
| `scene_pci_master(h, enable)` | 打开总线主控前须已取得 DMA 页。驱动先填好描述符与队列，再启用设备 |
| `scene_pci_msix_attach(h, fn, context)` | 主控关闭，MSI-X 表全部屏蔽时可绑定表项 0 到 BSP。失败时驱动自行决定是否轮询 |
| `scene_pci_msix_detach(h)` | 关闭主控后屏蔽并还原原始表项，释放向量。成功后才能释放处理函数上下文 |
| `scene_pci_msi_attach(h, fn, context)` | 主控关闭时可将单个 MSI 路由到 BSP，支持 32 和 64 位地址及独立屏蔽位，与 MSI-X 互斥 |
| `scene_pci_msi_detach(h)` | 关闭主控后禁用 MSI，恢复地址、数据、控制及可选屏蔽位，核对后释放向量 |
| `scene_pci_dma_free(h, buffer)` | 复位并关闭主控后归还原记录，清零缓冲和记录，拒绝旧代号、重复或跨设备释放 |
| `scene_pci_release(h)` | 已停止访问、释放中断和全部 DMA 且关闭主控时，撤销所有 MMIO 映射、归还空间、还原命令寄存器，句柄失效 |

驱动只接管固件已分配地址的内存设备。关闭译码后探测掩码，再恢复 BAR 并读回校验。
命令写限 16 位，避免清除状态。检查已知区域、其他设备的起始地址和已申请的完整区间。
未接管设备的 BAR 长度未知，仍要求固件分配互不冲突。不支持重排地址或 IOMMU。
当前 DMA 在 Q35 直通物理地址的相干内存上运行，要求可信设备。详见
[PCI 驱动资源顺序](https://docs.kernel.org/PCI/pci.html)和[块驱动](storage.md)。

## 用户态

`int pci_info(size_t index, struct scene_pci_info *info)` 调用 42 号 `PCI_INFO`。
参数依次为下标、输出地址、16 字节大小和三个零。返回 1 表示复制成功，
超出清单返回 0 且不访问输出。大小或保留参数不对返回 `-SCENE_EINVAL`，
命中条目但用户区不可写返回 `-SCENE_EFAULT`。

小端记录依次为 3 个 16 位数（段、厂商、设备）和 10 个字节（总线、设备号、功能号、
类、子类、编程接口、修订、头类型、标志、中断引脚）。标志位 0–3 依次表示
MSI、MSI-X、PCI Express 能力和布局异常。无物理地址、任意配置读取、写入或中断授权。
[验收和限制](../development/pci.md)。
