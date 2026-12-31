# 机内 C 编译器与自举

在普通启动的 Terminal 或串口执行以下命令。用尚未占用的输出路径、包名和版本。
前四行重建编译器，后四行用机内生成的编译器编译并运行素数筛。

```text
cc /share/cc.c /data/one.spk self 1
pkg install /data/one.spk
pkg run self /share/cc.c /data/two.spk self 1
pkg check /data/two.spk
pkg run self /share/primes.c /data/p.spk primes 1
pkg install /data/p.spk
pkg run primes 24
pkg run primes 1000 | wc
```

应输出 2 到 23 的九个素数，最后一行显示 `168 168 643`。
`pkg check` 核对可装载性，逐字节比较由下述独立回归完成。
也可以直接用 `cc /share/primes.c /data/p.spk primes 1`，省去编译器自举步骤。

## 编译自己的程序

```text
echo 'int main(void){puts("hello");return 0;}' > /data/hello.c
cc /data/hello.c /data/hello.spk hello 1
pkg install /data/hello.spk
pkg run hello
```

宿主机可执行 `.\run.ps1 --source .\example.c`，在终端中用 `/share/input.c` 作源路径。
只读复制单个文件，最多 128 KiB。命令格式为 `cc SOURCE OUTPUT NAME RELEASE`。
输出路径推荐使用 `/data`，版本范围 1 至 4294967295。包名以小写英文字母开头，
后续可用小写字母、数字、下划线和短横，最长 31 字节。成功退出 0，诊断退出 2。
编译器按卷修订号打开稳定读描述符，编译和链接完成后才写独占临时文件并发布。
失败时不替换已有目标。包运行时具有普通用户程序权限，请只执行可信源码生成的程序。

## 在机内重建系统命令

`/share/sdk/src` 包含原始的 `cat`、`echo`、`ls`、`pwd`、`sh`、`upper` 和 `wc` 源码。
可以用独立包名安装重建版，自带的 `/bin` 命令继续保留。下例输出 `HELLO`。

```text
cc /share/sdk/src/upper.c /data/up.spk up 1
pkg install /data/up.spk
echo hello | pkg run up
```

以下命令用独立包名重建 Shell。第一条管道应输出 `HELLO WORLD`。
接着启动交互式 Shell，执行 `cd /data` 和 `pwd`，最后用 `exit` 回到外层 Shell。
原有桌面和系统 Shell 保持不变。

```text
cc /share/sdk/src/sh.c /data/sh.spk sh 1
pkg install /data/sh.spk
pkg run sh -c 'echo hello world | upper'
pkg run sh
```

## 分别编译和链接

原版 Shell 可以和单独编译的 `string.c`、`memory.c` 一起重建。以下命令应输出 `GUEST`。

```text
cc -c /share/sdk/src/sh.c /data/sh.o
cc -c /share/sdk/src/string.c /data/str.o
cc -c /share/sdk/src/memory.c /data/mem.o
cc -o /data/local.spk local 1 /data/sh.o /data/str.o /data/mem.o
pkg install /data/local.spk
pkg run local -c 'echo guest | upper'
```

`cc -c SOURCE OUTPUT.o` 允许省略 `main`。用 `cc -o OUTPUT.spk NAME RELEASE INPUT.o ...`
链接一个或多个[目标文件](../api/runtime-linking.md)。直接运行 `cc` 最多可传 11 个目标文件，
通过 `pkg run` 最多 9 个。入口只能定义一次。各文件的 `static` 名称互不干扰，
可以用函数声明和 `extern` 变量声明引用其他文件。链接器优先使用输入文件中的定义，
仅为缺少定义的 SDK 函数生成运行库跳转桩。所有输入共用卷修订号，已有输出保持不变。

## 机内汇编

`cc -a SOURCE OUTPUT.o [-D SYMBOL]` 可处理一个 [NASM 语法](https://www.nasm.us/doc/nasm03.html)
子集。下面把原始内存拷贝例程与 `sh.c` 链接。安装后应输出 `ASSEMBLED`。

```text
cc -a /share/sdk/src/memory.asm /data/copy.o
cc -c /share/sdk/src/sh.c /data/main.o
cc -o /data/ash.spk ash 1 /data/main.o /data/copy.o
pkg install /data/ash.spk
pkg run ash -c 'echo assembled | upper'
```

[汇编器](../../../user/compiler/assembler.c)支持小写指令、`bits 64`、`default rel`、
`section .text`、`global`、`extern`、局部标签和分号注释。
`-D` 提供一个条件符号，支持 [`%ifdef`、`%ifndef`、`%else` 与 `%endif`](https://www.nasm.us/doc/nasm05.html)。
例如 `cc -a /share/sdk/src/runtime.asm /data/sys.o -D SCENE_SHARED` 只生成系统调用入口。
可用的操作包括通用寄存器间传送、基址加位移、显式 RIP 相对引用、
整数运算、移位、栈、条件跳转、调用、字符串拷贝和部分系统指令。
[宏展开器](../../../user/compiler/macros.c)支持 `%macro`、位置参数、`%+` 拼接、
`%assign` 和 `%rep`。每个宏最多 9 个参数，宏调用与重复合计最多 8 层，
每个重复块至多 4096 次。扫描预算为 1 MiB，展开结果最多 256 KiB。
常量表达式支持括号、加减和乘法。跳转先试短编码，逐轮放宽越界分支，
最多进行 64 轮布局。`.rodata` 中的 `dq` 可引用本文件内的代码标签。
尚不支持任意 NASM 语法、通用数据定义或比例变址。特权指令只能在内核态执行。

例如在终端运行 `cc -a /share/sdk/src/kernel/context.asm /data/context.o`
生成上下文切换目标。异常和中断入口的地址表由[内核链接过程](../api/runtime-linking.md)解析。

## 用原版 libc 静态链接

`cc -static OUTPUT.elf INPUT.o ...` 用输入文件中的全局 `_start` 作入口。
以下命令从启动归档所带的原始源码生成带独立系统调用入口和 `errno` 的 Shell。

```text
cc -a /share/sdk/src/runtime.asm /data/start.o
cc -c /share/sdk/src/runtime.c /data/libc.o
cc -c /share/sdk/src/string.c /data/strings.o
cc -c /share/sdk/src/memory.c /data/memc.o
cc -a /share/sdk/src/memory.asm /data/mema.o
cc -c /share/sdk/src/sh.c /data/shell.o
cc -static /data/sh.elf /data/start.o /data/shell.o /data/libc.o /data/strings.o /data/memc.o /data/mema.o
```

`/data/sh.elf` 是供启动归档使用的静态映像。当前普通启动只从只读归档
装载静态程序。要在本次开机内直接运行自己编译的应用，使用上文的包流程。

## 在机内链接内核

运行 `python tools/scenectl.py run --kernel-sdk` 或为 `image` 加同一选项。
在终端用 `cat /share/sdk/kernel.sh` 查看本次构建的命令。确保脚本所列的
`/data` 输出都不存在，然后执行 `sh -e < /share/sdk/kernel.sh`。
成功时终端打印 `Linked SceneOS kernel ELF`。产物是 `/data/kernel.elf`，
不会改写当前启动文件。任一命令失败都会停止，已成功写出的目标文件保留。

同一个 SDK 还可以独立重建 23 个系统程序。先用 `cat /share/sdk/user.sh` 检查输出路径，
再执行以下两行。两个脚本可在同一张空数据盘上各执行一次。

```text
sh -e < /share/sdk/user.sh
mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map
```

程序包括 `cc sh mkinit init cat echo ls pwd upper wc abi cpu lspci sleep mkdir rmdir rm mv cp play net netd counter`。
脚本单独编译用户态入口、系统调用封装、字符串、内存例程和文件复制实现。
`cp` 链接 `copy.o`，两个内存目标分别写入 `umem.o` 和 `umema.o`，可与内核输出并存。
`net` 链接网络客户端和 DNS，`netd` 链接 IPv4、DHCP、请求服务、TCP 和流处理。
`counter` 链接主题、剪贴板和 UTF-8 实现。机内独立编译的 `uutf8.o` 和内核的 `utf8.o` 须逐字节相同。
`user.map` 把这些程序在归档中的名称对应到新 ELF。详见[批量替换](user-programs.md)。

内核脚本汇编 7 个目标，直接编译 72 份原始 C 源码，最后执行
`cc -kernel /data/kernel.elf @/share/sdk/kernel.rsp`。可用 `cat /share/sdk/kernel.rsp`
查看 79 个输入，均为机内本次生成的 `/data/*.o`。
直接文件名和清单可以混用，详见[链接限制](../api/runtime-linking.md)。
在空盘上单独试编 C 源码可用以下命令。再次运行完整脚本前需腾出这些输出路径。

```text
cc -c /share/sdk/src/kernel/boot/limine_boot.c /data/limine.o -ffreestanding
cc -c /share/sdk/src/kernel/ranges.c /data/ranges.o -ffreestanding
cc -c /share/sdk/src/memory.c /data/mem.o -ffreestanding
cc -c /share/sdk/src/kernel/utf8.c /data/utf8.o -ffreestanding
cc -c /share/sdk/src/kernel/framebuffer.c /data/frame.o -ffreestanding
cc -c /share/sdk/src/kernel/acpi.c /data/acpi.o -ffreestanding
cc -c /share/sdk/src/kernel/hpet.c /data/hpet.o -ffreestanding
cc -c /share/sdk/src/kernel/madt.c /data/madt.o -ffreestanding
cc -c /share/sdk/src/kernel/irq.c /data/irqcore.o -ffreestanding
cc -c /share/sdk/src/kernel/key_state.c /data/keys.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_keyboard.c /data/ps2kbd.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_keyboard_protocol.c /data/ps2key.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_controller.c /data/i8042.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_mouse.c /data/ps2mse.o -ffreestanding
cc -c /share/sdk/src/kernel/ps2_mouse_protocol.c /data/ps2ptr.o -ffreestanding
cc -c /share/sdk/src/kernel/timer.c /data/pit.o -ffreestanding
cc -c /share/sdk/src/kernel/serial.c /data/serial.o -ffreestanding
cc -c /share/sdk/src/kernel/log.c /data/log.o -ffreestanding
cc -c /share/sdk/src/kernel/console.c /data/console.o -ffreestanding
cc -c /share/sdk/src/kernel/tsc.c /data/tsc.o -ffreestanding
cc -c /share/sdk/src/kernel/clock.c /data/clock.o -ffreestanding
cc -c /share/sdk/src/kernel/local_timer.c /data/lapic.o -ffreestanding
cc -c /share/sdk/src/kernel/timer_queue.c /data/timers.o -ffreestanding
cc -c /share/sdk/src/kernel/guard.c /data/guard.o -ffreestanding
cc -c /share/sdk/src/kernel/slab.c /data/slab.o -ffreestanding
cc -c /share/sdk/src/kernel/heap.c /data/heap.o -ffreestanding
cc -c /share/sdk/src/kernel/input.c /data/input.o -ffreestanding
cc -c /share/sdk/src/kernel/initramfs.c /data/newc.o -ffreestanding
cc -c /share/sdk/src/kernel/text_input.c /data/textkey.o -ffreestanding
cc -c /share/sdk/src/kernel/elf.c /data/loader.o -ffreestanding
cc -c /share/sdk/src/kernel/regions.c /data/regions.o -ffreestanding
cc -c /share/sdk/src/kernel/physical.c /data/physical.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/paging.c /data/paging.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/smp.c /data/smp.o -ffreestanding
cc -c /share/sdk/src/kernel/core/parallel.c /data/parallel.o -ffreestanding
cc -c /share/sdk/src/kernel/core/thread.c /data/thread.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/context.c /data/ctxcore.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/exceptions.c /data/idt.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/interrupts.c /data/ints.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/descriptors.c /data/gdt.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/apic.c /data/apic.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/pci.c /data/pcicfg.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/pci.c /data/pci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/pci_driver.c /data/pcidrv.o -ffreestanding
cc -c /share/sdk/src/kernel/arch/x86_64/ata.c /data/ata.o -ffreestanding
cc -c /share/sdk/src/kernel/core/block.c /data/block.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_pci.c /data/vpci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_block.c /data/vblk.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/ahci.c /data/ahci.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_rng.c /data/vrng.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_net.c /data/vnet.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/e1000.c /data/e1000.o -ffreestanding
cc -c /share/sdk/src/kernel/core/nic.c /data/nic.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/hda.c /data/hda.o -ffreestanding
cc -c /share/sdk/src/kernel/core/audio.c /data/audio.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/input/usb_hid.c /data/usbhid.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/usb.c /data/usb.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/xhci.c /data/xhci.o -ffreestanding
cc -c /share/sdk/src/text/keymap.c /data/keymap.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virgl.c /data/virgl.o -ffreestanding
cc -c /share/sdk/src/kernel/drivers/virtio_gpu.c /data/vgpu.o -ffreestanding
cc -c /share/sdk/src/kernel/graphics/display.c /data/display.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat_name.c /data/fatname.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat_transaction.c /data/fattx.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/fat32.c /data/fat32.o -ffreestanding
cc -c /share/sdk/src/kernel/fs/vfs.c /data/vfs.o -ffreestanding
cc -c /share/sdk/src/kernel/core/ipc.c /data/ipc.o -ffreestanding
cc -c /share/sdk/src/kernel/core/request.c /data/request.o -ffreestanding
cc -c /share/sdk/src/kernel/core/process.c /data/process.o -ffreestanding
cc -c /share/sdk/src/kernel/core/syscall.c /data/syscall.o -ffreestanding
cc -c /share/sdk/src/kernel/core/program.c /data/program.o -ffreestanding
cc -c /share/sdk/src/kernel/main.c /data/kmain.o -ffreestanding
```

该模式不预载用户态声明。尖括号先搜索 `/share/sdk/kernel/include/`，
再搜索公共 SDK。脚本使用原版 `scene/boot.h`、`scene/memory.h`、
`scene/utf8.h`、`scene/framebuffer.h`、`scene/physical.h`、`scene/paging.h`、
`scene/irq.h`、`scene/arch.h`、`scene/clock.h` 和 `scene/process.h`。`irqcore.o` 对应 C 注册表，`irq.o` 对应中断入口汇编。
双引号可读取私有头，例如 `"acpi.h"`、`"apic.h"` 和 `"regions.h"`。
文件系统使用同一份 `casefold.h`、`scene/fat32.h`、`scene/vfs.h` 和两个私有 FAT 头。
在 `-ffreestanding` 后可重复指定 `-D SYMBOL`，每个宏定义为 1。16 个参数的上限允许五对。
同名宏、带值的名字和其他选项会报错。普通内核不带测试宏。
加 `--lapic-scheduler` 启动时，脚本编译 `main.c` 会带 `-D SCENEOS_USE_LAPIC_SCHEDULER`。
其余选项相同。使用原版 [Limine 适配层](../../../kernel/src/boot/limine_boot.c)和
[协议头](../../../third_party/limine/limine.h)。普通脚本的输入不含宿主预编译的目标或归档。
若手动指定 System V `ar` 归档，
[机内链接器](../../../user/compiler/kernel.c)保留所有成员，第一轮记录节布局
和全局定义，第二轮从同一批只读快照复制数据、解析重定位。它按
[内核链接脚本](../../../kernel/linker/x86_64.ld)的布局生成静态 ELF，
保留常量出现的顺序，省略节目录和调试信息。详见[限制](../api/runtime-linking.md)。
普通启动默认不附带内核源码包。

## 语言和链接边界

- 每个源文件独立编译，程序入口 `int main(void)` 或 `int main(int argc, char **argv)`。
  支持带名字的函数声明和定义、递归、最多十二个整数、指针或结构参数、局部作用域、
  零初始化全局对象、一维和二维定长数组、标量局部初始化。数组允许嵌套列表和尾部补零。
  二维数组可省略最外层长度，由初始化列表推断。形参 `int a[][3]` 与 `int (*a)[3]` 等价，每次前进 12 字节，
  `sizeof(a[0])` 和 `sizeof(*a)` 都是 12。内层长度必须固定，每个源文件最多 256 种行类型。
  文件级整数初值使用整数常量表达式，按对象宽度截断，布尔值规范为 0 或 1。
  定长数组和固定布局结构可嵌套花括号，支持成员名指定初值。未指定部分及填充字节清零。
  已初始化的 `static const` 对象进入只读区。独立编译内核时可导出常量结构和数组，
  其中的函数指针成员可用已声明的同类型函数、
  `&函数名` 或零初始化。文件级对象指针可用零初始化。独立编译还可写 `&对象名`，
  要求目标是已声明的同类型非数组、非 TLS 对象，且指针槽位按 8 字节对齐。
  柔性数组结构及 TLS 暂不接受文件级显式初值。
  数组长度支持整数、括号、`sizeof` 及 `+ - * / % << >> & | ^`，位移量为 0 至 31，
  中间值限 0 到 2147483647。
  最终长度在 1 到 8388608 个元素间，还受所在存储区的字节上限约束。
- [预处理器](../../../user/compiler/preprocess.c)默认自动读取 `/share/sdk/include` 中实际的
  `scene.h` 和 `string.h`，按需包含 `errno.h`。默认尖括号只搜索该目录。
  支持对象宏、`#undef`、`#ifdef`、`#ifndef`、`#if defined(NAME)`、`#if !defined(NAME)`、`#elif defined(NAME)`、`#else` 和 `#endif`。
  `#if` 与 `#elif` 可用 `&&` 和 `||` 组合 `defined` 及其否定，先算 `&&`。
  预定义 `__x86_64__` 为 1。跳过非活动父分支和已有分支命中的后续 `#elif` 条件，仍检查指令嵌套。
- `-ffreestanding` 可在文件级静态对象前写 `__attribute__((used, section(".data.extra")))`。
  `used` 可省略，所有具名对象均保留。节名、存储及重定位限制见[运行时链接](../api/runtime-linking.md)。
  固定宽度整数、`uintptr_t` 与 `size_t` 由编译器提供。C 诊断使用 `cc 路径:行号  原因`。
  链接用户程序时，坏目标标明输入路径，检查整个程序的错误标明 `cc link`。
  每个文件最多 128 KiB，含头文件与预定义宏值的原始输入总计小于 256 KiB，展开后至多 256 KiB。
- C 源码先拼接反斜杠紧接 LF 或 CRLF 的物理行。保留原始字节预算和后续行号。
  函数宏接受 1 至 12 个具名参数。调用限一个逻辑行，支持嵌套括号、按位置转发和参数重排。
  字符和字符串内的逗号不分隔实参。实参不能为空或包含注释。暂不支持变参、字符串化和标记拼接。
- `#include "sub/local.h"` 从写有该指令的文件所在目录开始查找。嵌套包含返回后恢复外层目录。
  路径最多 96 字节，允许字母、数字、下划线、点和正斜杠。禁止绝对路径、空分量和独立的 `.`。
  连续两个点仅在独立编译模式下允许作为双引号路径开头的 `../`，且引用方和解析结果
  必须位于只读的 `/share/sdk/src/` 下。例如页表源码可读取 `"../../memory/guard.h"`。
  含入口文件的嵌套深度最多为 12。私有头中的声明不提供运行库导入。
- 支持 `volatile` 限定符、`_Bool` 和 `<stdbool.h>` 的三个宏。
  `<stdint.h>` 提供 `UINT8_MAX`、`UINT16_MAX`、`UINT32_MAX`、`UINT64_MAX` 和 `UINTPTR_MAX`。
  混音器使用同一头文件的 `INT16_MIN` 和 `INT16_MAX`，两者均按 `int` 求值。
  网络服务使用 `INT32_MAX` 限制句柄和比较回绕序列号，同时提供 `INT32_MIN`，两者均为 `int`。
  `UINT8_C`、`UINT16_C`、`UINT32_C` 和 `UINT64_C` 接收单个无后缀十进制或十六进制整数。
  前两种在目标平台按整数提升规则产生 `int`。
  整数后缀支持 `U`、`L` 和 `LL`。无符号标记可置于长度标记前后，例如 `2ULL` 和 `7llu`。
  双 L 的大小写必须一致。
  在当前 AMD64 目标上 `long` 与 `long long` 同为 64 位。
  文件级具名枚举支持隐式递增和显式值，常量表达式沿用数组长度的算术子集，
  允许 0 到 2147483647，枚举常量也可用于数组长度。
- 整数有 8、16、32 和 64 位，支持有符号和无符号运算、十进制、八进制与十六进制、
  字符与字符串、同类型指针相减、类型转换、`sizeof(类型或表达式)`、前后缀增减、复合赋值（含 `<<=`、`>>=`）、
  短路和条件表达式。支持 `if/else`、`while`、`do/while`、`for`、`break`、
  `continue` 和 `return`。支持具名结构、嵌套成员、具名和匿名联合、`long long`、
  `_Alignof(类型)` 和 `_Static_assert(常量表达式, "说明")`。断言和整数初值按目标平台的
  32/64 位有符号或无符号类型计算，支持算术、移位、按位、比较和逻辑运算。
  显式整数转换先按指定位宽截断和扩展，`_Bool` 只保留是否非零，再按整数提升规则参与运算。
  区分 `(uint16_t)-1 + 1` 的 65536 和 `(uint32_t)-1 + 1` 的 0。拒绝指针、结构及 void 转换。
  无符号运算按位宽回绕。拒绝有符号溢出、超出位宽的移位、负移位量及零除数。
  逻辑运算的两侧均须有效。数组长度和枚举仍使用前述范围。
  条件表达式可在两个同类型结构或联合之间选择。联合可用字节数组为带柔性数组的表头提供存储，
  例如 [MCFG 测试](../../../kernel/src/arch/x86_64/pci.c)。单独的 `{0}` 支持嵌套的首成员。
- 支持文件级 `typedef`、函数指针声明和间接调用，覆盖以参数、变量和结构成员保存的回调。
  直接和间接调用最多十二个显式参数。固定布局结构支持[按值传入和返回](../api/runtime-linking.md)。
  超出寄存器容量的结构整体放在栈上。含柔性数组的结构请通过指针传递。调用前先声明原型。
- 局部结构支持位置及成员名指定的初始化、嵌套花括号、同类型赋值和块内复合字面量。
  允许 `.backlog.capacity = n` 这样的嵌套成员路径。其后的下一个初始化项须重新指定成员。
  未指定部分清零。柔性数组只能放在有其他成员的结构末尾，不计入结构大小。
  结构成员和文件级对象定义可用 `_Alignas` 将对齐提高至 16 字节。TLS 仍至多 8 字节对齐。
  内置 `offsetof` 读取完整结构的成员偏移，支持点分隔的嵌套路径。
  数组花括号列表可写 `[常量下标] = 值`。后续位置从该下标递增，长度由最大下标决定，空位清零。
- 块内可写 `static` 对象在函数返回后保留数据。省略初值时从零开始，显式初值必须能在编译期确定。
  同名声明可在不同作用域使用，每个声明单独分配。支持标量、结构、定长数组和初始化时推断长度的数组。
- 局部和文件级数组支持从花括号推断长度。块内 `static const` 整数和枚举数组
  按元素对齐存入只读区，指定长度且省略初值时整块清零。字节数组还可用字符串初始化。支持匿名结构、匿名枚举、
  逗号分隔的声明、`static inline` 和 `static _Noreturn` 函数。`for` 的迭代部分可写多个逗号分隔的表达式。
- 相邻字符串自动拼接。文件级、局部和结构内的字节数组可以用字符串初始化。长度未指定时
  包含结尾零，固定长度可以刚好省掉结尾零，空间有余则补零。保留字符串中的零字节。
  块内匿名枚举可用 `sizeof` 计算常量，局部变量可以遮蔽外层枚举项。支持块内静态断言。
- 独立编译模式接受 `__asm__ volatile` 中的无操作数 `int3`、`pause`、`inb/inw/inl` 和 `outb/outw/outl`。
  端口约束 `Nd` 使用 DX，数据使用 AL、AX 或 EAX。另支持内核使用的
  [cpuid](../../../kernel/src/arch/x86_64/cpuid.h) 和带前后屏障的
  [rdtsc](../../../kernel/src/arch/x86_64/tsc.c) 模板及[整数、布尔值和回调指针的原子操作](../api/runtime-linking.md)。
  [描述符表](../../../kernel/src/arch/x86_64/descriptors.c)用二维数组分配辅助 CPU 栈和每核四个 IST。
  [APIC](../../../kernel/src/arch/x86_64/apic.c)用读写 EAX 的 `cpuid` 和固定约束的
  `rdmsr`、`wrmsr` 访问处理器特性和 APIC 基址寄存器。
  [多核启动](../../../kernel/src/arch/x86_64/smp.c)用带 `memory` 声明的 `sfence` 发布任务。
  [页表管理](../../../kernel/src/arch/x86_64/paging.c)还使用读写 CR3 和 `invlpg` 的 64 位模板。
  [上下文初始化](../../../kernel/src/arch/x86_64/context.c)读回 CR0、CR4，并用组合模板
  写入两个控制寄存器、执行 `fninit` 与 `fxrstor64`。C 目标为 `ctxcore.o`，切栈汇编为 `context.o`。
  [异常分发](../../../kernel/src/arch/x86_64/exceptions.c)用 CR2 取得缺页地址。
  [中断分发](../../../kernel/src/arch/x86_64/interrupts.c)使用 `sti`、`cli` 和读取 RFLAGS 的模板。
  只读汇编入口表作为外部数据导入，单个入口按函数引用。
  这些特权指令只在内核执行。其他模板和约束拒绝。
- 支持函数内的标号和向前、向后 `goto`。标号可以与普通局部变量同名，后接一条语句。
  每个函数最多 4096 个跳转。重复标号立即报错，未定义标号在函数末尾按引用位置报告。
- `switch` 需要花括号，标签放在该块的顶层，支持贯穿、嵌套、`break` 与外层循环的 `continue`。
  `case` 使用数组长度的常量表达式子集，也允许在前面写负号。
- 支持文件级零初始化 `_Thread_local`，可前置 `static` 或 `extern`。
  使用[本地执行模型](../api/runtime-linking.md)，链接器合并各文件的 TLS 块。
  `__builtin_trap()` 发出 UD2，用于 `_Exit` 意外返回的路径。
- 包模式从 SDK 原型导入系统 `scene-c@1`，例如 `puts`、`write_all`、`memcpy` 和 `scene_call`。
  遵守实际[运行库声明](../../../user/include/scene.h)。仅部分类型检查，`const` 不强制只读。
  栈为 64 KiB，不检查运行期递归深度、指针或数组下标。
- 解析深度限 56，函数局部存储限 32 KiB，零填充全局区限 12 MiB，带初值的数据限 128 KiB，机器码限 1 MiB。
  暂缺完整预处理、通用地址常量和浮点。尚不能独立构建内核或启动介质。

## 自举验收

初代由宿主 Clang 编译 [cc.c](../../../user/programs/cc.c)。
启动归档保留同一入口 `/share/cc.c` 和 `/share/compiler/` 下的 11 个原始文件。
宿主和机内都按入口中的包含顺序读取源码。单个文件的限制与整个翻译单元的限制分别检查。
机内直接生成 AMD64 指令、PC 相对引用、[ELF64 PIE 和应用包](../api/runtime-linking.md)。
没有运行期编译服务或可写可执行映射。应用经[包管理器](packages.md)启动。

`python tools/scenectl.py smoke --toolchain --virtio-disk --timeout 600` 在独立测试盘上
逐字节比较两代自编译包和两份素数程序，安装并执行，检查参数、退出码、递归、管道、
机内新增源码、29 组错误 C 输入与发布冲突。用自举编译器重建六个命令和 Shell，
以 `-c` 和标准输入检查引号、管道、追加、目录继承、错误码及 `exit`，
检查重复管道重定向、errno、真实 ABI 布局和目录标记。宿主重读日志区、目录树和双 FAT，按包格式重新封装
生成的 ELF，与临时产物和安装副本逐字节核对，打印 SHA-256。普通 `--console`
也执行分文件编译、链接、安装和管道，无需测试专用 init。

自举回归还将编译器自身编译成目标文件再链接，逐字节比对直出的包。
Shell 的两个 C 库和[内存汇编例程](../../../common/arch/x86_64/memory.asm)
均由机内编译器构建。将汇编目标换为宿主 NASM 的版本，包应逐字节相同。
另验机内汇编的 `scene_raw_call` 读取正确的进程号，18 组错误汇编输入均拒绝发布。
宿主以 NASM 为参照，比较普通内核全部 7 个汇编目标（`memory`、`halt`、
`descriptors`、`user`、`context`、`exceptions`、`interrupts`）和用户态
普通及共享入口的机器码、可见符号、调用重定位和入口表。32 个异常、16 个 IRQ
和 32 个 MSI 向量的引用必须逐一指向相同的代码偏移。另验文件内同名符号、
共享全局变量、缺失与重复定义、损坏目标及发布冲突。PIE 和静态链接用相反的文件顺序，
独立核对可写初值、节间对齐和填充。分别启动两种程序，验证跨文件修改、同名私有变量和 TLS。
宿主独立解析目标文件与
最终导入符号，再用 LLVM LLD 分别将机内生成的编译器、Shell 和跨文件程序链接成 PIE 和静态 ELF。

宿主按 CMake 输出的 `kernel/kernel-inputs.txt` 顺序，将全部 7 个内核汇编目标
替换为机内产物，保留 Clang 的 C 目标，用 LLD 和原链接脚本生成
`bin/scene-kernel-rebuilt.elf`。必须与普通内核的入口、4 个装载段头和段内字节
完全一致，含 Limine 请求、段权限及零填充范围。第二次启动使用此内核、
含机内链接的四个静态程序的临时归档和全新数据盘。通过 COM1 运行跨文件 TLS
程序和管道，使用机内编译器重建静态编译器、Shell、`mkinit` 及全部 7 个汇编目标，
宿主逐字节核对两轮结果。两份各超过 68 KiB 的输入验证嵌套包含和同名文件查找，
另查错误文件名及行号、私有头导入限制和非法路径。通过脚本生成内核。12 组错误或冲突链接覆盖截断归档、入口缺失、
符号冲突和缺失、错误节权限、重定位类型、索引、范围、重叠、溢出及已有文件。
检查原文件内容保持不变，失败时没有新输出或残余暂存文件。

将同一批 5 个不访问硬件的 C 目标及 `memory.o` 链入[用户进程](../../../user/compiler/tests/spans.c)，
检查乱序相邻区间、空洞、非固件重叠、半开边界、地址溢出、不完整内存图和双向重叠复制。
还检查 UTF-8 四字节标量、错误恢复和截断，以及帧缓冲行距、颜色和边界。
用未对齐的 RSDT 和 XSDT 验证表查找，检查校验和、越界地址和截断。
在[中断路由进程](../../../user/compiler/tests/routes.c)内链接同一批 MADT、IRQ 和内存目标。
检查 LAPIC、x2APIC、双 I/O APIC、覆盖路由、超 4 GiB 地址和 15 处逐项损坏的记录。
用可控的中断屏蔽状态验证注册失败回滚、间接回调、注销和状态恢复。
另将机内生成的键盘状态和两份协议目标与 Clang 生成的[测试代码](../../../user/compiler/tests/devices.c)
链接，双向验收结构按值传参与返回、十二个混合宽度参数、栈对齐、隐藏返回地址和嵌套调用。
还核对双寄存器不足时整份结构入栈，后续整数继续使用空闲寄存器。拒绝长度错误的 Clang 只读常量节。
还检查 Pause 序列、重复按键、LED 重试、鼠标协商、溢出丢弃和横向滚动。
将同一份 `tsc.o` 链入[计时测试](../../../user/compiler/tests/timing.c)，检查 CPUID、计数器、
单字节布尔交换与相邻字节、8/16/32/64 位整数原子操作、比较失败回写、加减回绕、原子按位或、
两种位宽的首尾零位计数、调度优先级表、时间校正、换算饱和和本地定时器舍入。
另验稀疏二维数组、回调参数、行地址、对齐和 `+a` 输出地址仅求值一次。
验证联合布局、条件表达式仅执行选中分支、结构返回后的独立性。检查结构数组与二维数组的单零初始化、
六种线程栅栏以及 8 位和 16 位比较失败回写时的相邻元素。
检查 251 个编译错误和 8 组错误清单，另测 16 个命名节成功、第 17 个失败。
用获取和释放序读写函数指针，实际调用后用顺序一致的写清空。
宿主核对 72 个 C 目标的符号、重定位、
固件签名、只读 TLS 地址常量及其对齐和零填充区。后续启动检查单调时钟推进、
PCI ECAM、MADT、IRQ 注册和上线 CPU 数。另一次链接混用路径和多份清单，加入
[稀疏回调表](../../../user/compiler/tests/callbacks.c)和空目标至 128 个。检查同一目标内的稀疏可写指针、
仅由回调表引用的外部函数、局部函数及空槽。另检查以零覆盖地址后原槽不再有重定位。保留空节引入的对齐填充。两种输入顺序都按各自的完整清单验收。
同一目标中交错声明的两个命名节要分别归并，核对节序号、对齐、填充和目标地址。
把两个机内生成的汇编目标 `desc.o`、`context.o` 打入测试归档，改用该归档重链，要求与普通内核逐字节一致。
对同一批输入另用 LLD `-O0` 链接，关闭常量合并。只去掉参照文件的
节目录字段及最后一个装载段之后的内容，其他字节必须与机内产物完全一致。

机内构建的 [`mkinit`](user-programs.md) 用替换表装入 23 个刚链接的静态程序。
宿主按目标文件中的符号和重定位重算代码，检查完整指令、填充、只读常量、数据及 TLS，
并用 LLD 独立链接。网络、音频、文件、Shell 与包管理五种专项配置另编译各自的 `init`，
核对 CMake 宏和实际启动路径。网络专项还编译 `tnetd.o`，只在四次网络专项启动中
替换 `/bin/netd`，接收专项 `init` 的 `STOP`，回复后退出并由内核回收网卡资源。
普通版不得包含该字面量和对应的 `memcmp`、`request_reply` 调用。
串口测试覆盖中文路径、重名保护、跨目录移动及删除。
核对 20 组原有无效输入、20 份坏替换表及混用两种替换方式的错误。
让含空格的中文源路径和直接参数两种输入生成相同的归档，再用恰好 64 KiB 的
512 对替换表检查每项内容。
第二次启动还从反序清单重打包满容量 SDK，覆盖 512 个普通文件、256 个隐式目录
和 126 字节路径。文件余量小于待补目录数时，让部分测试文件分布在多级子目录下，
同时测满两项上限。`/data/full.cpi` 必须逐字节还原第二次启动的原始归档。
另用默认运行清单生成 `/data/boot.cpi`，不携带可选的内核和用户程序编译输入和测试数据。
完整 newc 归档须与宿主独立生成的参照逐字节一致。
另用 Clang 在关闭优化的情况下独立编译 HID 和键盘布局。按表名提取 9 张表，依机内顺序
比对全部 4620 字节，包括未指定键位的零值、修饰键、小键盘导航与组合字符。
还比对 VirGL 的 4 段着色器、对齐填充和 6 个三角形索引，共 700 字节。
核对 FAT 文件名处理的 210 条 Unicode 折叠记录、替换字符和 13 个长名偏移，共 3377 字节。
从同一份 [main.c](../../../kernel/src/main.c) 生成启动入口及 17 个专项变体。第二次启动用
`sh -e < /share/variants.sh` 构建共 34 个测试目标。用 Clang 独立预处理各入口，
对照调用、诊断字符串、三个定时标记和异常入口的断点指令。核对 `boot_info` 的布局和大小。
用 Clang 独立编译适配层，对照三个 Limine 请求节的标志、对齐和全部 480 字节，
检查 11 个局部对象的偏移与长度。检查先写辅助参数、再发布次级 CPU 入口的指令顺序。
先链接包含 128 个目标的清单，再用两个归档成员替换最后一个空目标，检查成员总数超限的诊断。
第三至四十次启动由 LLD 用机内目标链接内核测试代码，保留同名的测试源文件。
先检查物理页保留、位图选址、对齐连续分配、碎片、耗尽与回收。第四次检查私有页表创建、
共享分支同步、失败回滚、跨页复制和抢占。地址空间及程序测试各自用机内编译器重新编译
`paging.c`，分别指定 `-D SCENEOS_SPACE_SELF_TEST` 和 `-D SCENEOS_PROGRAM_SELF_TEST`。
仅这两份页表目标具有故障注入接口。仅多核测试使用机内以 `-D SCENEOS_SMP_SELF_TEST`
生成的 `thrsmp.o`，检查在等待线程切栈前发生的唤醒或取消。
检查 slab 回收、96 个线程的轮转与栈回收、加权抢占、延迟抢占、定时队列扩容与取消、
至少四核下的并发分配、远程 TLB 失效和迁移、
启动归档容量与回滚、输入队列唤醒与订阅、PS/2 文本输入。程序测试另带 `/bin/lifecycle`。
用带同一程序测试宏的 `progtest.o` 检查完整的 16 个参数、过长字符串和不可读地址。
后两条路径经 `goto done` 释放已复制参数。网络、音频、文件和 Shell 测试的 `program.c`
同时传入各自的测试宏及 `SCENEOS_CHECK_PROGRAM_SLABS`，保留退出时的对象回收检查。
用机内编译的 ELF 加载器和私有区域代码检查 TLS 保护页、旧程序、分配回滚、映像冲突及匿名页隔离。
进程测试核对 512 字节初始浮点映像、x87、MMX、XMM0 至 XMM15、FS 基址与 GS 选择子隔离。
在支持硬件虚拟化的环境可[严格检查两种 SIMD 异常](build-and-run.md)。
断点测试使用 `-D SCENEOS_EXCEPTION_SELF_TEST` 构建 `idtist.o`，检查向量 3 切换到 IST4。
用普通 `idt.o` 验证内核缺页和线程保护页写入的故障地址、访问类型和权限。
另用 `-D SCENEOS_FORCE_PIC` 构建 `intspic.o`，检查 PIC 与 PIT 下的抢占和输入唤醒。
用八个 CPU 槽位检查本地定时器的周期、单次触发、排空与 PIT 恢复。
用 `-D SCENEOS_PCI_SELF_TEST` 构建 `pcitest.o`，经 ECAM 和 CF8/CFC 分别枚举设备，
核对 QMP 报告的功能与已分配 BAR，另逐行比对两条路径下的全部功能和 BAR 记录。
检查 MSI-X 的占用和恢复、DMA 回滚、xHCI 移除和重启。
用 `-D SCENEOS_BLOCK_SELF_TEST` 构建 `blktest.o`，在独立临时盘上检查 ATA、virtio-blk、
AHCI 的排队、慢写、取消、刷盘和回读，核对整个磁盘内容。块服务和三种驱动均由机内编译。
先检查 virtio-blk 的 MSI-X 和 AHCI 的 MSI，再分别配合 `intspic.o` 经 CF8/CFC 重测。
要求轮询时完成中断数为零、仅启动核处理队列，注入错误后仍可恢复。
另用隔离以太网对端检查 virtio-net 与 e1000。分别通过 ECAM 和强制 PIC 的 CF8/CFC 启动，
检查设备中断与轮询、随机源短读、DHCP 续租与重新获取、DNS、UDP、TCP 重传和半关闭、
Shell 管道、FAT32 请求与响应及 DMA 回收。
用 `-D SCENEOS_AUDIO_SELF_TEST` 单独编译 `audtest.o`。对 MSI 和 PIC 轮询各启动一次，
采集 48 kHz 双声道输出，核对并发混音限幅、音量、单声道与立体声重采样、部分排空、
设备空闲后重启和队列回收。普通版使用不带测试代码的 `audio.o`。
第 32 次启动使用 `intspic.o`、CF8/CFC、USB 键盘和相对鼠标。关闭 i8042，
键盘和鼠标各热插拔一次，要求三次上线均无 MSI-X 中断。
第 33 次使用相同的 PIC 与配置端口，以 PS/2 驱动二维 virtio-gpu 桌面，复位后检查完整画面。
第 34 和 35 次用 `vfiles.o` 连续启动同一测试盘。在一次多批次释放中模拟部分扇区写回后断电，
重启时按日志恢复 4 个扇区，继续释放剩余 14 个簇，复核长文件名、别名、目录修订号与两份 FAT。
第 36 次用 `vshell.o` 检查共享偏移、管道并发、命令重定向和回收。两种变体分别定义
`SCENEOS_FILES_SELF_TEST`、`SCENEOS_SHELL_SELF_TEST`，至少两个 CPU 参与读写。
第 37 次用 `ipctest.o` 验证八核收发掩码 255、八个阻塞发送者、FIFO 顺序、超时、
撤权和接收者退出。第 38 次切到 PIC，移除 HPET，要求 TSC 回退和单核掩码 1。
第 39 和 40 次用 `progslab.o`（只定义 `SCENEOS_CHECK_PROGRAM_SLABS`）检查软件包安装、
私有运行库和升级拒绝。在版本切换中断后重启，恢复 2 个扇区并核对版本历史和回滚。
第四十一至四十七次启动直接使用机内
`bin/scene-kernel-native.elf` 和 `bin/initramfs-native.cpio`。先移除 Q35 的 HPET，
核对 TSC 频率与 PIT 实测值一致，再恢复 HPET。两次均检查 COM1 IRQ4 输入、管道和
Shell 重启。第 43、44 次分别接入 virtio-net 和 e1000，在受限用户网络下核对地址租约、
回环 TCP 请求、半关闭、管道响应和 FAT32 读回。再分别用 PS/2 和 USB 键鼠验收窗口、终端、
Counter、拼音和 FAT32 中文路径。第 47 次使用 USB 和 virtio-gpu，要求初次显示和复位恢复均有 MSI-X 中断。
在具备 OpenGL 的宿主，可给 `--toolchain` 追加 `--toolchain-virgl`。另两次用同一内核和归档
启动 VirGL，分别检查八窗口预览中的复位重放和渲染器断开后的固件显示回退。
普通内核的全部目标已在机内从源码重建。初代工具链、部分用户程序、专项测试代码及外层启动介质仍依赖宿主。
