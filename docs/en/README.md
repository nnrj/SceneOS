# SceneOS English documentation

## Project documentation

- [Vision and design principles](project/vision-and-principles.md)
- [System architecture](project/architecture.md) · [From boot to desktop](project/architecture.md#from-boot-to-desktop) · [From input to display](project/architecture.md#how-input-reaches-the-screen)
- [Implementation roadmap](project/roadmap.md)
- [Compatibility policy](project/compatibility-policy.md)
- [Licensing policy](project/licensing.md)

## Development documentation

- [Build, run, and bootstrap](development/build-and-run.md)
- [Repository layout and source index](development/repository-layout.md) · [Kernel and drivers](development/repository-layout.md#kernel-and-drivers) · [Built-in GUI apps](development/repository-layout.md#built-in-gui-apps) · [Command-line programs](development/repository-layout.md#command-line-programs)
- [Coding and interface guidelines](development/coding-guidelines.md)
- [Early exceptions and physical memory](development/early-exceptions-and-memory.md)
- [Hardware interrupts and early time base](development/interrupts-and-time.md)
- [Firmware tables and PCI](development/pci.md)
- [USB input and hotplug checks](development/usb.md)
- [HDA playback and checks](development/audio.md)
- [Network devices, IPv4 and private peer checks](development/network.md)
- [User-space automation and desktop review](development/automation.md)
- [Input core and PS/2 devices](development/input-and-ps2.md)
- [BSP kernel threads](development/kernel-threads.md)
- [x86-64 Ring 3 test](development/ring3.md)
- [Boot filesystem and ELF64 programs](development/user-programs.md)
- [Application packages, side-by-side runtimes and rollback](development/packages.md)
- [Native C compiler and bootstrap](development/native-compiler.md)

## API documentation

- [API documentation index](api/README.md)
- [Boot contract](api/boot-contract.md)
- [Processors and parallel jobs](api/cpu.md)
- [PCI inventory and configuration reads](api/pci.md)
- [Interrupt and time interfaces](api/interrupt-and-time.md)
- [Input event interfaces](api/input-events.md)
- [USB xHCI and HID](api/usb.md)
- [PCM audio output](api/audio.md)
- [IPv4 service, UDP and TCP](api/network.md)
- [Kernel thread interfaces](api/kernel-threads.md)
- [Physical pages and reservations](api/physical.md)
- [Kernel heap and slab caches](api/heap.md)
- [Paging and permission queries](api/paging.md)
- [Processes and system calls](api/process.md)
- [Block devices and storage](api/storage.md)
- [Display, input and window protocol](api/desktop.md)
- [SceneOS automation protocol](api/ai-operation-protocol.md)
- [Runtime linking and dependency policy](api/runtime-linking.md)
