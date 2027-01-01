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
索引最多 512 个普通文件和 256 个隐式目录，拒绝截断、无尾标、重复名、
文件与目录冲突、点路径、链接和越界项。访问 `/share/sdk/include/scene/abi.h`
可读取实际公共头，`/share/sdk/src` 提供 Shell、六个命令、`mkinit`、启动汇编、系统调用封装、字符串与内存库的原始源码。
`/share/cc.c` 是编译器入口，按原相对路径读取 `/share/compiler/` 下的实现文件。
`--programs` 检查乱序、冲突、文件和目录各自的容量边界以及失败回滚。
`--files` 检查相对路径、目录枚举与保护。可用 `cat /share/sdk/include/scene/newc.h` 查看上限。

### 在终端重建启动归档

```text
cat /share/sdk/boot.list
mkinit /data/boot.cpi
```

[`mkinit`](../../../user/programs/mkinit.c) 按清单生成独立的 newc 文件。
输出必须是新文件，当前启动介质保持原样。清单包含自身，默认跳过可选的
内核与用户程序源码、私有头和构建脚本。可用 `mkinit 输出 清单 归档名 源路径` 指定替换，
最多 6 对。例如先完成[静态 Shell 构建](native-compiler.md)，再执行
`mkinit /data/next.cpi /share/sdk/boot.list bin/sh /data/sh.elf`。

用 `python tools/scenectl.py run --kernel-sdk` 启动，选一张输出路径空闲的数据盘，
在终端依次执行以下命令，重建 23 个静态程序并装入新归档。

```text
sh -e < /share/sdk/user.sh
cat /share/sdk/user.map
mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map
```

`mkinit 输出 清单 @替换表` 逐对读取两行，第一行是清单里的归档名（如 `bin/init`），
第二行是源文件绝对路径（如 `/data/init.elf`）。源路径最多 1023 字节，允许中文和空格，
无需加引号。拒绝控制字符、反斜杠、空组件和点路径。换行规则同清单。每个归档名
只能替换一次。替换表上限为 64 KiB、512 对，不能留空、嵌套或混用命令行替换对。
两个文件均在同一卷版本下读取。任一输入无效都会取消发布。

自定义清单每行一个相对路径，接受 LF、CRLF 和无末尾换行的最后一行。
未替换的文件从同名绝对路径读取。路径必须在 `bin/` 或 `share/` 下，
使用可打印 ASCII，最长 126 字节。清单必须含 `bin/init`，不能有空行、
反斜杠、空组件、点路径、重复项或文件与目录冲突。清单最多 64 KiB，
归档最多 16 MiB。程序须有 AMD64 ELF64 可执行或 PIE 文件头，实际装载时
仍由系统验证段布局和依赖。记录按名字节序排列，程序权限为 0755，
其他文件为 0444。输入和输出遵守[卷版本及独占发布规则](../api/storage.md)。

启动线程开启两个 PIT tick 的时间片，从只读根加载 `/bin/init` 和[自动化服务](automation.md) `/bin/aid`。
用户运行库在私有栈读取参数，调用 C 的 `main` 并将返回码传给 `_Exit`。
初始进程创建并回收 `/bin/echo`，随后等待 `/bin/desktop`。`echo` 将参数、空格和换行
合并到一个 1024 字节缓冲区，短行一次写出，避免并发启动的服务在参数间插入消息。
更长的输出按参数边界分批写出。串口依次出现

```text
ELF64 entry: /bin/init
SceneOS user program launched by init
Init waited for /bin/echo
Desktop ready
```

[串口模式](build-and-run.md)下 init 直接启动和等待 `/bin/sh`，退出后重启。
Backspace 或 DEL 删除一个 Unicode 标量，Ctrl+U 清空本行，Ctrl+C 放弃编辑，
Ctrl+D 在空行结束当前输入，非空时提交该行。Ctrl+C 不终止正在运行的程序。
输入 `cat | upper`，再输入一行，确认大写结果后在空行按 Ctrl+D 回到提示符。

桌面通过[窗口协议](../api/desktop.md)与独立的图形程序通信。终端连接
Shell 的输入、输出和错误流。应用通过[系统调用](../api/process.md)访问文件、
进程和消息。`--shell` 和 `--files` 用专项程序替换桌面，结束后启动线程回收
init，串口报告 `Init process reaped`。运行库的架构入口、系统调用和整数复制
位于 `user/arch/x86_64`，`user/libc` 提供字符串与内存操作、输出、进程和消息函数。
它使用 SceneOS 早期接口，尚未提供完整 POSIX 兼容性。

## 静态程序加载边界

内核按 [ELF 程序头](https://gabi.xinuos.com/elf/07-pheader.html)校验小端
x86-64 静态 ET_EXEC。最多 64 个程序头和 4096 个映像页。PT_LOAD 按虚拟地址
递增排列，不允许共页。必须可读，禁止同时可写可执行，文件与虚拟地址页内偏移
一致，入口必须位于可执行段的文件数据内。空白前缀、尾部和 BSS 清零。拒绝
解释器、动态链接、可执行栈、越界文件和用户栈保留区冲突。加载失败时
由进程创建路径回滚整个未发布的地址空间。

## 静态 TLS

用户编译选项采用 local-exec。链接脚本将 `.tdata` 和 `.tbss` 放入只读 PT_TLS
程序头，即使没有初始化数据，可写 PT_LOAD 也须与只读段分开分页。加载器接受
至多一个非空 TLS 模板，内存长度至多 64 KiB，对齐至多 4096。初始化部分
必须与不可执行的 PT_LOAD 的文件字节和虚拟地址一致。允许纯零填充模板。

线程指针位于栈下保护页的下方一页，`FS:0` 保存自身地址。按
[LLD 的 x86-64 Variant II 计算](https://github.com/llvm/llvm-project/blob/main/lld/ELF/InputSection.cpp)，在指针下方预留对齐填充，
使模板起点与原虚拟地址对齐余数相同。映射私有可写 NX 页后复制初始化数据，
其余清零。下方保留一页，禁止映像覆盖。无 PT_TLS 的旧程序无需额外页。
`_Thread_local` 可用于静态程序，运行库已使用它保存 `errno`。

## 动态程序

[机内 C 编译器](native-compiler.md)可在普通终端中编译目标文件，链接动态程序并生成应用包。

普通终端可执行 `calc '(1.5+2)*3' | cat`，输出 `10.5`。同一套算术实现由静态
桌面计算器使用，也构建为 `scene-arithmetic@1`。后者和命令行计算器都使用
`scene-c@1`。用户态加载器会把同一库身份解析到进程内同一模块。

在 `user/loader/runtime.cmake` 用 `scene_shared(target identity sources...)`
构建库，`scene_pie(name sources...)` 构建程序。通过 `scene_needs(target library)`
声明每条直接依赖。构建工具将程序和库分别放入启动归档的 `bin/` 和 `share/`。
编译器使用 PIC，链接使用 SysV 哈希、立即绑定、不可执行栈和 RELRO。
现阶段使用默认可见性和[动态启动 ABI](../api/runtime-linking.md)，库接口需避免同名冲突。

改动公共头、用户库或装载器时，保留[历史样本](../project/compatibility-policy.md)原始字节。
`--shell` 先用 Clang 检查声明并解析实际动态导出，再从只读归档加载旧程序。

`python tools/scenectl.py smoke --shell --cpus 4 --timeout 45` 运行实际管道、
跨库调用和独立子进程，校验构造与反向析构顺序、跨页零初始化、TLS 对齐、
错误码、RELRO/代码写保护与数据页不可执行。仅该专项打包的异常映像用于检查
缺库、错误身份、库名中的路径分隔符、符号缺失、错误表项、越界和栈权限。逐一核对退出码
126、诊断和应用输出为空，最后从相对路径再次成功启动。

## 验收

`python tools/scenectl.py smoke --programs --timeout 25` 增加独立的
`/bin/lifecycle`。它在两个进程树中检查参数、数据段、跨页 BSS、父子消息、
访问错误后重试等待、只读代码页错误和孤儿收养。内核另行验证损坏归档和
27 种 ELF 字段错误、物理页与堆占用恢复。TLS 验收覆盖跨页模板、跨页清零、
非零对齐余数、休眠前后错误码、保护页故障、无 TLS 旧映像和 8 处分配失败回滚。
专项还检查非阻塞等待、拒绝未授权
显示和输入访问，以及桌面提交错误缓冲区或越界矩形的错误返回。

匿名内存测试逐一注入三页及三级中间表的 6 个分配失败，保留已有映像和保护页，
实际映射满 32 MiB 后拒绝追加，再核对物理页和页表。用户程序覆盖 32 个槽位、
同址隔离、清零复用、错误释放、越过上下界、释放后访问和 NX 页执行故障。
正常退出、故障和孤儿回收均纳入两轮资源核对。

## 用户态命令行

`cpu` 输出当前核号、可调度核和[允许核运行列表](../api/process.md)。`cpu 0`
绑定自身并打印。启动时指定 `--cpus 4` 后试 `cpu 1 cpu`，子进程应打印 `CPU 1`
与 `Allowed 1`。`cpu 1 calc 1+2 | cat` 将计算器绑定在逻辑核 1，父 Shell 掩码不变。
程序名含斜杠时直接使用路径，其他名称在 `/bin` 下解析。索引无效返回 2，
启动失败返回 127，子进程异常返回 1，其余情况传回子进程退出码。

`lspci` 列出本次启动识别的 [PCI 功能](pci.md)。可用 `lspci | upper` 或
`lspci > /data/pci.txt`。命令只读启动快照，未提供配置写入或热插拔刷新。

`/bin/sh` 接受 `-c` 单条命令或从标准输入逐行读取。用 `sh -e < 文件` 运行脚本时
隐藏提示符，遇到首个返回非零的命令或管道即停止，传回其状态。管道取末段退出码。
也会执行末尾没有换行符的最后一行。支持单引号、双引号、反斜杠、
最多八段管道、首段输入重定向和末段覆盖或追加。无斜杠的程序名在 `/bin` 查找。
内建命令有 `help`、`cd`、`exit`。工具包括 `echo`、`cat`、`ls`、`pwd`、
`upper`、`wc`、`calc`、`sleep`、`mkdir`、`rmdir`、`rm`、`cp` 和 `mv`。当前没有变量展开、通配符、后台任务和作业控制。

`calc (1.5+2)*3` 输出 `10.5`，支持正负号、四则运算和括号。按双精度近似计算，
四舍五入显示至多六位小数。每个十进制数最多 15 个数字，数值和中间结果的绝对值
最多 10 亿，递归深度至多 32。语法错误、越界和除零返回 2。普通桌面验收通过
键盘输入 `calc 11/10`，在终端滚屏后检查 `1.1`。

在终端执行 `sleep 0.5` 等待半秒，休眠期间计数器仍可操作。参数是一个非负秒数，
小数点后至多九位。输入不合法或截止时间溢出返回 2。运行库 `sleep_until` 接收
绝对单调纳秒。`--programs` 检查过去、无效和未来截止值。`--shell` 检查小数、
错误参数、溢出和 `sleep 0.001 | wc` 的管道结束。

在终端或 Files 文件名编辑框按 Ctrl+Shift+U，输入一到六个十六进制数字，例如
`1f680`。预览出现后按 Enter、空格或点击预览插入 🚀。退格修正，Esc 取消。
输入不会直接执行命令。缺字显示方框，保存时保留原始 UTF-8。

输入 `e` 后按 Ctrl+Shift+U、输入 `301`、回车，可看到 `é`。在图形终端或 Files
编辑框里，左右键一次移过整个组合，退格或 Delete 一次删除整个组合。
Shift 选区、复制、粘贴和命令行保留原字节。规范等价的文件名仍可能指向不同文件。

F9 或 Ctrl+空格切换[离线拼音](input-and-ps2.md)。在终端输入 `echo ` 后按 F9，
输入 `nihao`，两次空格确认，再回车。再次按 F9 恢复原布局。宽字符占两个终端格。
在终端或 Files 名称框输入 `nihaoshijie`，按两次 6 得到“你好世界”。
按 6 到 8 或点击选词，Page Up 和 Page Down 翻词组页。退格撤销上一次选择。
F8 或任务栏布局按钮切换 US、INTL、DE 和 AR。INTL 下单引号再按 E 得到 é，
DE 下右 Alt 加 E 得到 €。要试用阿拉伯语，请用 US 输入 `echo ` 后按三次 F8，
依次按 S、B、L 得到 سلام，回车运行，F8 切回 US。B 同时输入两个字母，
可用左右键按逻辑顺序移到中间。删除、复制与文件名使用原始字符。
图形终端按扩展字素簇编辑，最多提交 4095 个 UTF-8 字节
和换行。每个参数最多 1023 字节加终止符。左右键、Home、End、退格和 Delete 编辑行，
上下键浏览当前终端最近 32 条非空命令，越过最新一条时恢复草稿、选区和插入点。
无选区时按 Esc 或 Ctrl+C 清空编辑行。Ctrl+C 暂不向程序发信号。
滚轮每格回看三行，Page Up、Page Down 翻页时保留一行重叠，打字回到实时输出。
最多保留 16,384 个字素簇和换行标记，改变尺寸后按新列宽重新折行。
Ctrl+D 关闭整个会话的输入。超限输入会阻止回车执行，按 Esc 清行。
用 Start、Win、Ctrl+Esc 或 F1 启动图形程序，直接输入 `counter`、`calculator` 或 `terminal` 返回提示。
Calculator 支持小数、括号、四则运算与连续计算。回车或等号求值，退格修正，C 清空。

添加图形应用时，在 `user/CMakeLists.txt` 和 `tools/scenectl.py` 加入可执行文件，
在 `user/desktop/windows.c` 的应用目录中指定名称、路径、图标和颜色。程序入口先调用
`window_register` 再绘制并提交，循环使用 `window_event` 接收事件，处理关闭和输入丢失。
同名实例的进程、窗口、输入和退出回收彼此独立。

```sh
cd /data
echo "hello SceneOS" | upper > msg.txt
cat msg.txt
wc -c < msg.txt
ls /bin
```

在空的数据目录下，`ls -p` 给子目录附加斜杠。创建与删除命令接受多个路径，
逐一报告失败。以下例子先建目录，再读写文件，最后清理本例创建的内容。

```sh
mkdir /data/work
echo note > /data/work/a.txt
ls -p /data
cp /data/work/a.txt /data/work/b.txt
mv /data/work/b.txt /data/note.txt
cat /data/note.txt
rm /data/work/a.txt /data/note.txt
rmdir /data/work
```

`cp` 复制普通文件，包括只读归档中的程序和资源。副本无执行权限。`mv` 可在
`/data` 内移动文件及整个目录。两者均拒绝覆盖已有目标，多个源需要已有目标目录。
参数错误返回 2，单项失败返回 1 并继续后续路径。`cp` 使用 `/data` 根目录下的独占
`.TMP` 文件，完整写入后才发布。复制时排斥源文件写者。若其他进程提交数据盘变更，
本项复制会中止并清理暂存。异常退出可能留下临时文件。参见[存储接口](../api/storage.md)。

长名可用单引号或双引号包住空格。例如在空的数据目录执行

```sh
mkdir "/data/课程 笔记"
echo 你好 > "/data/课程 笔记/Résumé.txt"
cat "/data/课程 笔记/résumé.txt"
ls "/data/课程 笔记"
```

桌面键盘可输入 `echo 10 > /data/`，按 F9，输入 `nihao`，两次空格确认，再按 F9
和回车。用相同方式输入 `cat /data/你好` 即可读回 `10`。程序枚举长名请用
`listdir_ex` 和 `SCENE_FILENAME_CAP`，路径使用 `SCENE_PATH_CAP`。

`python tools/scenectl.py smoke --files --cpus 8 --virtio-disk` 让八个子进程按核绑定，
通过继承的追加描述符各写两条 73 字节记录，同时独立打开并读取参考文件，检查坏地址
不推进偏移。父进程核对 16 条记录的长度、内容与各写入者顺序，移除临时文件。
两次启动都检查读写核掩码和资源回收，宿主核对盘上目录树。

`--shell` 还测试[服务请求](../api/process.md)。八个客户端各发送 16 条 2048 字节请求，
检查 FIFO、伪造身份被覆盖、回包尾部清零、无效地址可重试、循环请求拒绝、
授权和撤销、第三方和迟到应答拒绝、异常退出及跨核回收。普通邮箱在请求期间仍能使用。

`python tools/scenectl.py smoke --shell --cpus 8 --timeout 45` 同时运行八个写进程
和八个读进程。写进程共享只读归档偏移，每个进程取 64 条记录写入同一管道。
读进程经 IPC 汇报，父进程核对全部 512 项的编号、校验字段与各发送方序号。
在写满时检查失败复制和偏移，单独验证跨环尾整页传输和最后一个对端关闭时
的 EOF 与 EPIPE。串口须出现全核读写掩码以及管道、文件和进程全部回收。
可用 `--shell --cpus 4 --accel whpx --timeout 45` 或 `--accel kvm` 重跑。

`--shell` 从管道输入连续多行并检查提示符，也检查错误命令清理、读端关闭、
8193 字节通过 4096 字节管道、重定向文件内容和返回状态。

## 应用按钮

计数器、计算器和设置共用按钮。悬停显示边框，按住时加深，在原按钮上松开才执行。
拖到其他控件或窗口后松开、按 Esc 均取消。Tab 和 Shift+Tab 顺序或反向移动焦点。
计数器可按空格或 Enter 执行当前按钮，未选择时默认加一。计算器空格触发焦点按钮，
Enter 仍然求值。设置按行移动，左右键选择，Enter 应用。

## 设置

按 Win+I 或依次按 F1、上、Enter 打开 **Settings**。再次选择会回到同一窗口。用上下键选行、
左右键调整，也可以点击选项。日间与夜间主题适用于桌面和五种内置窗口。
缩放为 100%、125% 或 150%，放不下窗口的选项显示为灰色。键盘布局、拼音开关
与 F8、F9 同步，指针速度为一半、正常或 1.5 倍。

- 在选项行按 Enter 或点击 Apply 立即试用。Esc 放弃未应用的编辑。
- Defaults 选中初始值（日间、100%、US、关闭拼音、正常速度），仍需应用或保存。
- S 或 Save 应用并保存到数据盘。重启后使用同一磁盘即可恢复。没有可写数据盘时仍可试用。
  冲突时检查 `/data/SCENE.CFG` 与 `/data/SCENE.TMP`，先保留自己的文件。
  重新启动后才会重新读取外部修改的设置。

## 跨窗口复制粘贴

在终端输入 `2+3`，按 Ctrl+Shift+C 复制。打开 Calculator，按 Ctrl+V 粘贴，
回车得 5。按 Ctrl+C 复制结果，Alt+F4 返回终端，Ctrl+A 全选后 Ctrl+V 替换原式。
桌面右下角短暂显示 Copied、No copy、Empty 或 Cleared。

- Ctrl+Shift+C 或 Ctrl+Insert 复制，Ctrl+V、Ctrl+Shift+V 或 Shift+Insert 粘贴。
  Ctrl+Shift+Delete 清空。内容保留到下一次复制、清空或桌面退出，和宿主剪贴板隔离。
- 终端中按 Ctrl 加等号或加号放大，Ctrl 加减号缩小。也可在客户区按住 Ctrl 滚动滚轮。
  Ctrl+0 恢复 16 逻辑像素。范围 14 至 28，步长 2，右下角显示非默认字号。
  每个终端独立，重新打开回到默认值。缩放会重新换行，保留原文、回看位置及选区。
- 终端单击输入行定位，拖动选择输入或输出，含回看内容。双击按字符类别选词，
  三击选中一行。也可以按 Shift 加左右键、Home 或 End 选择输入。右键、菜单键或 Shift+F10
  打开复制、粘贴、全选输入菜单。Ctrl+C 在有选区时复制并撤销选区，无选区时清行并保留剪贴板。
  Ctrl+Shift+C 无选区时复制整条输入。输入或粘贴会替换输入行选区，只有回车才提交给 Shell。
  跨行复制时自动折行直接拼接，硬换行变为空格。复制超过 4095 字节时整次拒绝。
- Files 列表按 Ctrl+C 复制所选项的绝对路径，空目录复制当前路径。对话框中
  Ctrl+Shift+C 复制编辑栏内容，粘贴插入光标处。Ctrl+C 清空输入并保留剪贴板。路径含空格或 Shell 特殊字符时自行加引号。
- Counter 和 Calculator 也可用 Ctrl+C 复制。前者只接收一到四个数字，
  后者接收最多 95 字节的数字、空格、小数点、括号与四则运算符，按回车才求值。

## 文件管理器

用 Win+E 或在 Start 中打开 **Files**，默认显示 `/data`，未挂载时显示根目录。点击左侧位置，
或选择目录后按 Enter。每个实例拥有独立的工作目录。选中文件后，Open 显示前
4096 字节的文本或十六进制预览，Info 分页显示完整文件名。预览不会执行程序。

| 操作 | 键盘和鼠标 |
| --- | --- |
| 选择与翻页 | 单击、上下键或滚轮选择。左右键、Page Up 和 Page Down 翻页。Home 返回第一页，End 选中本页末行 |
| 打开与返回 | 双击、Open 或回车打开。Esc 或 Alt+左退出预览。Alt+上、Up 按钮或退格返回父目录。F5 刷新 |
| 后退与前进 | Alt+左、Alt+右，地址栏左侧的方向按钮或鼠标后退和前进侧键 |
| 按钮 | Tab 或 Shift+Tab 切换，空格激活。回车不会确认删除或传输。按下后移出按钮松开即可取消 |
| 新建 | Ctrl+Shift+N、+Dir 或 n 创建文件夹，+File 或 f 创建空文件。名称不含斜杠 |
| 改名与详情 | F2 更改当前名称，Alt+Enter 或 i 查看完整名称与大小 |
| 复制与移动 | c 复制普通文件，m 移动文件或目录。输入完整目标名，如 `/data/备份.txt` 或 `../notes`，禁止覆盖 |
| 删除 | Del 进入确认页，按 Y 或点 Delete 永久删除，按 Esc 取消。只允许删除文件与空目录 |

每个窗口最多记住 16 个目录位置，返回时重新读取目录。文件系统版本相同才恢复原页和选中行。
历史目录失效时显示错误并保留当前位置。后退再进入其他目录会清除前进历史。
大小列按空间显示字节或缩略单位，Info 显示精确字节数。

编辑时直接键入空格，F9 切换拼音，Ctrl+C 清空，回车确认，Esc 取消。
字母快捷键使用小写，拼音开启时可改用按钮。更名后按[目录索引](../api/storage.md)
跟随新位置。其他进程写入数据盘后若出现 Files changed，请刷新并重新选择。
长时间复制可按 Esc 取消，写入中的块操作会先返回，随后清理暂存文件。
源文件使用稳定只读引用，和命令行 cp 共用暂存与发布代码。尚无递归目录复制、
回收站或可写文本编辑器。

### 拖放与文件剪贴板

按住文件或目录行并拖动。指针下的加号表示窗口接受拖放协议，减号表示不能投放。
具体位置和权限由接收窗口检查。拖动中按 Esc 取消。

- 在同一窗口松到文件夹行，或拖至另一 Files 窗口的文件夹行或列表空白处。
  空白处表示当前目录。窗口重叠时可先拖标题栏让出空间。
- 也可在列表选中条目后按 Ctrl+C 或 Ctrl+Shift+C，进入目标目录后 Ctrl+V。
  确认页可用左右键翻阅完整路径。点击 Copy 或按 c 复制普通文件，点击 Move 或按 m
  移动可写文件或目录树，Esc 取消。不会覆盖已有目标。其他窗口的列表需要 F5 刷新。
  若卷版本改变，须重新选择、复制。文件编辑框粘贴的是路径文本。
- 把文件拖到终端会在光标处插入双引号包围的绝对路径，自动分隔相邻参数。
  例如先键入 `cat` 再拖入带空格的文件，核对后回车。未结束的引号或转义、
  过期版本及超长输入会拒绝插入，此时按 Esc 清行。拖放不改变剪贴板。
