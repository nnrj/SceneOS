# Repository layout

```text
boot/                 Limine configuration and future boot resources
cmake/toolchains/     host-independent cross-toolchain descriptions
docs/zh, docs/en      peer bilingual documentation
include/scene         ABI and text interfaces shared with user programs
common/text           shared key maps, composition and UTF-8 implementation
common/arch/x86_64    integer copy and fill for kernel and user programs
common/memory.c       byte comparison and overlapping moves
user/arch/x86_64      user entry and raw system calls
user/x86_64.ld        user image layout and static TLS template
user/libc             static user runtime
user/graphics         user drawing, font, Pinyin, wallpaper and pointer
user/include          runtime, drawing and window protocol headers
user/programs         independent ELF64 programs including sh and double-precision calc
kernel/include/scene  kernel module interfaces
kernel/src/arch       architecture-specific implementation
kernel/src/boot       boot protocol adapters
kernel/src/core       kernel foundations
kernel/src/drivers    bus discovery and device drivers
kernel/src/graphics   early boot scene, restricted display and input calls
kernel/src/fs         VFS paths and references, FAT32 directories, VFAT names, data and journal recovery, pipes and descriptors
kernel/src/tests      kernel edge cases enabled by self-test build options
kernel/linker         architecture linker scripts
third_party/          pinned third-party sources and provenance
third_party/text      bitmap, width and Pinyin data with license notices
tools/text_assets.py  offline verification and pinned asset conversion
tools/                build, image, diagnosis, and bootstrap orchestration
```

`build/` and `.scene-sdk/` are untracked. NNOS remains a read-only reference in
its neighboring repository; its build artifacts and complete source tree do
not belong in SceneOS.

