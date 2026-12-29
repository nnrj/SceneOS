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

## 语言和链接边界

- 单一翻译单元，入口 `int main(void)` 或 `int main(int argc, char **argv)`。
  支持带名字的函数声明和定义、递归、最多六个整数或指针参数、局部作用域、
  零初始化全局对象、单维定长数组和标量局部初始化。
- 类型有有符号的 `char`、`int`、`long`、`void` 和指针。当前 `size_t` 作为非负长度使用，
  与 `long` 共用运算规则。支持十进制和十六进制、字符与字符串、类型转换、
  `sizeof(类型)`、索引、取址、解引用、整数运算、比较、短路和简单赋值。
  支持 `if/else`、`while`、`for`、`break`、`continue` 和 `return`。
- [内建函数](../../../user/compiler/amd64.c)按名称和参数数量绑定系统 `scene-c@1`，
  包括 `puts`、`read`、`write_all`、`open`、`close`、`strlen`、`memcpy` 和 `scene_call`。
  使用者须遵守实际[运行库声明](../../../user/include/scene.h)。只检查部分类型错误。
  栈为 64 KiB，不检查运行期递归深度、指针或数组下标。
- 解析深度限 56，单个函数局部存储限 32 KiB，全局存储限 12 MiB，机器码限 1 MiB。
  暂缺完整预处理、结构、浮点、跨文件链接和汇编器。尚不能独立构建内核或启动介质。

## 自举验收

初代由宿主 Clang 编译 [cc.c](../../../user/programs/cc.c)。
启动归档按同一包含顺序原样拼接编译器各部分到 `/share/cc.c`。
机内直接生成 AMD64 指令、PC 相对引用、[ELF64 PIE 和应用包](../api/runtime-linking.md)。
没有运行期编译服务或可写可执行映射。应用经[包管理器](packages.md)启动。

`python tools/scenectl.py smoke --toolchain --virtio-disk --timeout 120` 在独立测试盘上
逐字节比较两代自编译包和两份素数程序，安装并执行，检查参数、退出码、递归、管道、
机内新增源码、错误诊断与发布冲突。宿主重读日志区、目录树和双 FAT，按包格式重新封装
生成的 ELF，与临时产物和安装副本逐字节核对，打印 SHA-256。普通 `--console`
也执行编译、安装和管道，无需测试专用 init。
