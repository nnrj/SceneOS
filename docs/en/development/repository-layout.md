# Repository layout

```text
boot/                 Limine configuration and future boot resources
cmake/toolchains/     host-independent cross-toolchain descriptions
docs/zh, docs/en      peer bilingual documentation
include/scene         ABI shared by the kernel and user programs
user/libc             static user runtime and entry
user/programs         independent ELF64 programs
kernel/include/scene  kernel module interfaces
kernel/src/arch       architecture-specific implementation
kernel/src/boot       boot protocol adapters
kernel/src/core       kernel foundations
kernel/src/graphics   current framebuffer validation layer
kernel/src/tests      kernel edge cases enabled by self-test build options
kernel/linker         architecture linker scripts
third_party/          pinned third-party sources and provenance
tools/                build, image, diagnosis, and bootstrap orchestration
```

`build/` and `.scene-sdk/` are untracked. NNOS remains a read-only reference in
its neighboring repository; its build artifacts and complete source tree do
not belong in SceneOS.

