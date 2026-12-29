# API 文档

API 文档面向驱动、系统服务和应用开发者。现有契约包含启动、内核和首批系统调用。

- [启动协议契约](boot-contract.md)
- [处理器与并行任务](cpu.md)
- [PCI 枚举与配置读取](pci.md)
- [中断与时间接口](interrupt-and-time.md)
- [输入事件接口](input-events.md)
- [USB xHCI 与 HID](usb.md)
- [PCM 音频输出](audio.md)
- [IPv4 服务、UDP 与 TCP](network.md)
- [内核线程接口](kernel-threads.md)
- [物理页分配与保留](physical.md)
- [内核堆与 slab 对象缓存](heap.md)
- [分页与权限查询](paging.md)
- [进程与系统调用](process.md)
- [块设备与存储](storage.md)
- [显示、输入与窗口协议](desktop.md)
- [SceneOS 自动化操作协议](ai-operation-protocol.md)
- [运行库与动态依赖策略](runtime-linking.md)

稳定版之前 API 允许变化；调用方和双语文档必须随实现同步。
