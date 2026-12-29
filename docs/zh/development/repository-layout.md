# 仓库结构

```text
boot/                 Limine 配置和以后使用的启动资源
cmake/toolchains/     主机无关的交叉编译工具链描述
docs/zh, docs/en      同级维护的双语文档
include/scene         内核与用户程序共享的 ABI 及文本接口
common/text           两侧共享的键位、组合输入和 UTF-8 实现
common/arch/x86_64    内核与用户程序共享的整数复制和填充
common/memory.c       字节比较和可重叠移动
user/arch/x86_64      用户程序入口和原始系统调用
user/x86_64.ld        用户映像布局与静态 TLS 模板
user/libc             静态用户运行库
user/graphics         用户态绘图、字体、拼音、壁纸和指针
user/include          运行库、绘图与窗口协议头文件
user/programs         独立 ELF64 程序，含 Shell 和双精度计算器 calc
kernel/include/scene  内核公开的模块间接口
kernel/src/arch       架构相关实现
kernel/src/boot       启动协议适配
kernel/src/core       内核基础设施
kernel/src/drivers    总线枚举与设备驱动
kernel/src/graphics   早期启动画面、受权显示与输入接口
kernel/src/fs         VFS 路径与引用、FAT32 目录、VFAT 长名、数据、扇区日志与恢复、管道和描述符
kernel/src/tests      按自测构建选项启用的内核边界测试
kernel/linker         架构链接脚本
third_party/          固定来源和许可证的第三方内容
third_party/text      只读点阵、字宽、拼音表及许可声明
tools/text_assets.py  离线校验与定版资源转换
tools/                构建、镜像、诊断和 bootstrap 编排
```

`build/` 和 `.scene-sdk/` 不进入版本控制。NNOS 保持在相邻仓库中作为只读参考，
不得把其构建产物或整个源目录复制进 SceneOS。

