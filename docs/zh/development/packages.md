# 应用包与并列运行库

在仓库运行 `.\run.ps1`。需要已挂载的数据盘。以下命令在 SceneOS 的 Terminal 中输入。
普通启动附带两个单位换算应用包，不自动安装或执行。

```sh
pkg check /share/units1.spk
pkg install /share/units1.spk
pkg run units 1 mi km
pkg install /share/units2.spk
pkg run units 68 f c | cat
pkg versions units
pkg deps units
pkg rollback units
pkg run units=2 100 c f
pkg list
pkg use units 2
```

第一版使用 `scene-units@1` 的四参数接口，支持 m、km、mi、ft、kg、lb。
第二版使用 `scene-units@2` 的结构体接口，另支持 c、f、k。三个结果应为
1.609344、20、212。回滚后指定第二版运行一次，`pkg list` 仍显示 `units 1`。
`pkg use` 持久切换。重复安装相同版本会失败，已有安装用 `pkg versions` 查看。
`pkg deps NAME[=VERSION]` 显示实际加载来源。无效用法返回 2，加载或存储错误返回
126，应用正常返回时透传状态。单位换算仅供一般计算，沿用 calc 数值范围和六位小数舍入。

## 打包与导入

先在主机仓库目录构建。以下命令生成一个不同身份的换算程序，输出路径需空闲。

```powershell
python tools/scenectl.py build
python tools/package.py distance 1 build/dev/bin/units1.elf build/dev/distance.spk --lib scene-units@1=build/dev/bin/scene-units@1.elf --bind scene-c@1=system
.\run.ps1 --package build/dev/distance.spk
```

在 Terminal 运行 `pkg check /share/input.spk`，确认来源后再运行
`pkg install /share/input.spk` 和 `pkg run distance 1000 m km`。结果应为 1。
主机只将文件放入只读归档，不改写已有数据盘。也支持 `scenectl.py image --package FILE`。
可从 `/data` 指定一个包。普通 FAT 文件没有直接执行权限。

- 输入必须符合[动态启动约定](../api/runtime-linking.md)。`--lib NAME=FILE` 和
  `--store NAME=FILE` 可重复，分别填入逻辑私有目录和私有版本库。
  `--bind NAME=lib|store|user|system` 精确绑定库身份与来源，失败时不回退。
- 可单独执行 `python tools/package.py scene-units@1 1 build/dev/bin/scene-units@1.elf build/dev/runtime.spk --library`。
  用户级库按 SONAME 分开保存，共享库也需先安装。包的发行号和库的 ABI 主版本相互独立。
- `pkg check` 和安装只处理依赖、重定位、权限与入口，不调用构造函数。
  CRC32 用于发现内容损坏。无发布者验证、应用沙箱或系统级 ACL。
  只运行可信程序。应用拥有普通用户程序的文件和通信能力，可能修改此单用户卷上的其他数据。
  安装不触网，系统自带的 PIE 始终从启动归档取库。

## 事务及验收

版本记录位于 `/data/Packages/NAME/00000001.SPK` 起的连续十六进制序列。
[文件系统](../api/storage.md)的 STABLE 读取排斥写入，运行和依赖查询在读取前记录仓库目录及
每个访问的版本目录，完成装载后复核。缺失的可选依赖也受仓库目录保护。
重定向到其他目录不会使包快照失效。安装、切换和回滚仍执行整卷版本检查。
激活前只写独占临时文件，最后一次 PUBLISH 发布完整包或指向旧包的选择记录。
失败时按描述符清理。中断可能留下未发布的 `/data/????????.PKG` 或空目录，
不会被选择。最终刷新结果不明时重新挂载并检查 `pkg list`。
版本记录不自动删除，每个身份最多 1024 条。手动破坏或删除记录可能导致拒绝加载。

`python tools/scenectl.py smoke --packages --cpus 4 --ahci-disk --timeout 75`
在专用 `packages-test.raw` 上执行真实命令。首次安装、检查、切换、回滚、
已损坏或缺库升级、绑定冲突和多版本共存都要符合预期。用写满的管道让 `pkg deps`
在读取用户级库后暂停。并发创建和删除无关文件应成功，原样写回已查库的首字节
必须拒绝本次依赖查询并返回 126。主机逐字节检查两份 FAT、
目录树、包和选择记录，在模拟发布第二版的目标目录写入后保留两扇区撤销日志。
重启必须先恢复原先选择、执行新旧程序，再回滚至用户库版本。最后核对簇可达性、日志清理、
所有进程及文件对象回收。另用 `--console` 或 `--headless` 验证普通启动命令。
未验证物理断电或设备忽略刷新。
