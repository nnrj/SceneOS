# 启动文件系统与 ELF64 程序

## 普通启动

```powershell
python tools/scenectl.py smoke --timeout 15
Get-Content build/dev/serial.log -Tail 10
```

构建生成独立的 `scene-kernel.elf`、`init.elf`、`sh.elf` 和各工具。准备介质时，
`scenectl.py` 按文件名排序，将用户程序写入无压缩的
[CPIO newc](https://docs.kernel.org/driver-api/early-userspace/buffer-format.html)
归档 `/boot/initramfs.cpio`。[Limine 配置](https://github.com/Limine-Bootloader/Limine/blob/trunk/CONFIG.md)
通过 `module_path` 装入该模块。归档不含主机时间戳。内核只借用模块字节，
索引最多 64 个普通文件，拒绝截断、无尾标、重复名、点路径、链接和越界项。

启动线程开启两个 PIT tick 的时间片，从只读根加载 `/bin/init`。
用户运行库在私有栈读取参数，调用 C 的 `main` 并将返回码传给 `_Exit`。
初始进程创建并等待 `/bin/echo`，启动线程最终回收初始进程。串口依次出现

```text
ELF64 entry: /bin/init
SceneOS user program launched by init
Init waited for /bin/echo
Init process reaped
```

当前屏幕仍是静态启动画面。串口输出由真实用户程序通过[系统调用](../api/process.md)
写出。运行库位于 `user/libc`，提供入口、字符串与内存操作、输出、进程和消息函数。
它使用 SceneOS 早期接口，尚未提供完整 POSIX 兼容性。

## 加载边界

内核按 [ELF 程序头](https://gabi.xinuos.com/elf/07-pheader.html)校验小端
x86-64 静态 ET_EXEC。最多 64 个程序头和 4096 个映像页。PT_LOAD 按虚拟地址
递增排列，不允许共页。必须可读，禁止同时可写可执行，文件与虚拟地址页内偏移
一致，入口必须位于可执行段的文件数据内。空白前缀、尾部和 BSS 清零。拒绝
解释器、动态链接、TLS、可执行栈、越界文件和用户栈保留区冲突。加载失败时
由进程创建路径回滚整个未发布的地址空间。

## 验收

`python tools/scenectl.py smoke --programs --timeout 15` 增加独立的
`/bin/lifecycle`。它在两个进程树中检查参数、数据段、跨页 BSS、父子消息、
访问错误后重试等待、只读代码页错误和孤儿收养。内核另行验证损坏归档和
17 种 ELF 字段错误、物理页与堆占用恢复。专项结束仍运行普通启动链。

## 用户态命令行

`/bin/sh` 接受 `-c` 单条命令或从标准输入逐行读取。支持单引号、双引号、反斜杠、
最多八段管道、首段输入重定向和末段覆盖或追加。无斜杠的程序名在 `/bin` 查找。
内建命令有 `help`、`cd`、`exit`。工具包括 `echo`、`cat`、`ls`、`pwd`、
`upper` 和 `wc`。当前没有变量展开、通配符、后台任务和作业控制。

```sh
cd /data
echo "hello SceneOS" | upper > msg.txt
cat msg.txt
wc -c < msg.txt
ls /bin
```

`--shell` 从管道输入连续多行并检查提示符，也检查错误命令清理、读端关闭、
8193 字节通过 4096 字节管道、重定向文件内容和返回状态。
