# API documentation

This documentation targets driver, system-service, and application developers.
Current contracts cover boot, the kernel and initial system calls.

- [Boot contract](boot-contract.md)
- [Processors and parallel jobs](cpu.md)
- [PCI inventory and configuration reads](pci.md)
- [Interrupt and time interfaces](interrupt-and-time.md)
- [Input event interfaces](input-events.md)
- [USB xHCI and HID](usb.md)
- [PCM audio output](audio.md)
- [IPv4 service, UDP and TCP](network.md)
- [Kernel thread interfaces](kernel-threads.md)
- [Physical pages and reservations](physical.md)
- [Kernel heap and slab caches](heap.md)
- [Paging and permission queries](paging.md)
- [Processes and system calls](process.md)
- [Block devices and storage](storage.md)
- [Display, input and window protocol](desktop.md)
- [AI operation protocol draft](ai-operation-protocol.md)
- [Runtime linking and dependency policy](runtime-linking.md)

Before the stable release, APIs may change, but callers and both documentation
languages must change with the implementation.
