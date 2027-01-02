# SceneOS 中文文档

## 项目文档

- [愿景与设计原则](project/vision-and-principles.md)
- [系统架构](project/architecture.md) · [从开机到桌面](project/architecture.md#从开机到桌面) · [从键盘输入到屏幕显示](project/architecture.md#从键盘输入到屏幕显示)
- [实现路线图](project/roadmap.md)
- [兼容性政策](project/compatibility-policy.md)
- [许可证策略](project/licensing.md)

## 开发文档

- [构建、运行与环境引导](development/build-and-run.md)
- [仓库结构与源码索引](development/repository-layout.md) · [内核与驱动](development/repository-layout.md#内核与设备驱动) · [内置图形应用](development/repository-layout.md#内置图形应用) · [命令行程序](development/repository-layout.md#命令行程序)
- [编码与接口约定](development/coding-guidelines.md)
- [早期异常与物理内存](development/early-exceptions-and-memory.md)
- [硬件中断与早期时间基准](development/interrupts-and-time.md)
- [固件表和 PCI](development/pci.md)
- [USB 键鼠与热插拔验收](development/usb.md)
- [HDA 输出与播放验收](development/audio.md)
- [网卡、IPv4 和隔离对端验收](development/network.md)
- [用户态自动化和桌面确认](development/automation.md)
- [输入核心与 PS/2 设备](development/input-and-ps2.md)
- [BSP 内核线程](development/kernel-threads.md)
- [x86-64 Ring 3 专项](development/ring3.md)
- [启动文件系统与 ELF64 程序](development/user-programs.md)
- [应用包、并列运行库和回滚](development/packages.md)
- [机内 C 编译器与自举](development/native-compiler.md)

## API 文档

- [API 文档索引](api/README.md)
- [启动协议契约](api/boot-contract.md)
- [处理器与并行任务](api/cpu.md)
- [PCI 枚举与配置读取](api/pci.md)
- [中断与时间接口](api/interrupt-and-time.md)
- [输入事件接口](api/input-events.md)
- [USB xHCI 与 HID](api/usb.md)
- [PCM 音频输出](api/audio.md)
- [IPv4 服务、UDP 与 TCP](api/network.md)
- [内核线程接口](api/kernel-threads.md)
- [物理页分配与保留](api/physical.md)
- [内核堆与 slab 对象缓存](api/heap.md)
- [分页与权限查询](api/paging.md)
- [进程与系统调用](api/process.md)
- [块设备与存储](api/storage.md)
- [显示、输入与窗口协议](api/desktop.md)
- [SceneOS 自动化操作协议](api/ai-operation-protocol.md)
- [运行库与动态依赖策略](api/runtime-linking.md)
