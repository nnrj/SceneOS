# 显示、输入与窗口协议

## 进程和权限

普通启动由 `/bin/init` 启动只读归档中的 `/bin/desktop`。内核在发布进程和
授予权限期间禁止 BSP 调度，按初始进程身份和归档文件对象核对。PID 不复用。
主输入队列仅授权桌面读取。内核可独立订阅。每个图形客户端在私有地址空间中运行，通过
[进程邮箱](process.md)提交绘制命令。客户端不能直接读取键鼠队列或映射帧缓冲。

`include/scene/abi.h` 定义以下系统调用。23、24、25、28 仅授权给桌面进程。
权限不足返回 `-EACCES`，无可用 32 位 RGB 显示返回 `-ENOENT`。
用户指针无效返回 `-EFAULT`。

| 编号 | 名称 | 参数和结果 |
| --- | --- | --- |
| 23 | DISPLAY | 向 `scene_display_mode` 写入像素宽、高，成功返回 0 |
| 24 | PRESENT | 读取 `scene_blit` 并复制矩形，成功返回 0 |
| 25 | INPUT | 输出 `scene_event` 的地址、绝对单调纳秒截止时间。成功返回 1，超时返回 0，取消返回 `-ECANCELED` |
| 26 | TRY_WAIT | 所有父进程均可调用。参数同 WAIT，子进程运行中返回 0，回收成功返回 PID |
| 27 | WINDOW_PARENT | 仅桌面直接子进程可取得服务 PID，其余返回 `-EACCES` |
| 28 | INPUT_RAW | 输出 56 字节 `scene_raw_event`。截止时间和返回值同 INPUT |

普通桌面用 INPUT_RAW 读取指针及 KEYCODE 按下、释放和重复。键位见 `scene/keys.h`，
flags 位 0、1 表示按下和重复。位 2（SCENE_RAW_GAP）仅标记主队列溢出后首次成功
入队的事件。来源序列号、读取时累计丢失数和保留零字段保持原格式。
INPUT 和 INPUT_RAW 共用一个读取位置和待重试事件。写回失败保留原始事件。

`scene_blit.pixels` 指向用户态首像素，`stride` 以像素计，范围为宽度至 4096。
`x, y, width, height` 指定非空、完全在屏幕内的目标矩形，`reserved` 必须为 0。
参数越界返回 `-EINVAL`。源色为 0xAARRGGBB，透明度已由用户态合成。
内核按行分块校验和复制，按帧缓冲通道位置写 RGB。多核下至少 65536 像素的
矩形按行分给[在线处理器](cpu.md)，全部完成后再返回。遇到无效源页时其他行
可能已经显示。内核不保证整帧原子刷新。

INPUT 的截止时间为 0 时轮询，`UINT64_MAX` 表示无限等待。按键包含 US 布局的
可打印码点、编辑动作或 Ctrl+C、Ctrl+D，保留修饰键。指针包含相对位移、
纵向 `wheel`（向上为正）、水平 `horizontal`（向右为正）、五键和变化位。
`horizontal` 与键盘的 `key` 共用存储，事件保持 32 字节。
若写回失败，当前事件保留至下次读取。驱动及 IRQ 仍只负责
[原始输入](input-events.md)。桌面负责位置、命中测试、焦点与事件路由。

## 用户态窗口

`user/include/window.h` 定义 124 字节的 `window_packet`。每个客户端占一个窗口。
桌面为自己启动的直接子进程预留一个位置，核对内核提供的发件 PID 和消息长度。
`window_register(width, height, flags)` 通过 WINDOW_PARENT 查找桌面，发送 REGISTER
（10）并在同一 5 秒截止时间内等待 REGISTERED（11）。客户端取得成功回执后才能绘图和
启动子进程。无权限返回 `-EACCES`，通信错误或超时返回 `-EIO`。

- 请求的 x 为协议版本 1，y 与 color 为零，key 允许下述文本、剪贴板与拖放标志。
  width 和 height 为像素数，最小 192×64，最大为桌面宽减 4、高减 102。
- 应答的 x 为版本，宽高为分配结果。key 为 0 或正错误码，封装函数返回其负值。
  几何、标志或版本无效为 EINVAL，重复申请为 EBUSY，像素分配失败为 ENOMEM。
  旧式 OPEN（1）仍支持最初两个应用的默认尺寸，无应答。
- FILL、TEXT、COMMIT（2–4）要求已分配客户区。第一次提交后窗口可见并接受输入。

坐标相对于客户区，图形裁剪到边界。TEXT 最多 95 个 UTF-8 字节，字号为 1 至 8
倍。绘制命令先写暂存区，COMMIT 后才将改动的行交给合成器。指针单独覆盖，
移动时从已合成画面恢复原区域。窗口移动、切换和关闭触发重新合成。
合成画面与背景共用一段按分辨率申请的[匿名内存](process.md)。
每个窗口另申请一段保存前台和暂存像素。启动失败或回收客户端时归还，应用无权直接访问。

桌面按焦点发送 KEY，左键按下产生客户区 CLICK 或标题栏动作。非拖动时的滚轮或
非左键变化以 WINDOW_POINTER 发给指针下的客户区，不切换焦点。其 pointer 载荷与
文本共用空间，含 wheel、horizontal、buttons 和 changed。计数器向上、向右滚或按下
附加键时递增，向下、向左滚或按下侧键时递减，在 0 至 9999 间循环。CLOSE 请求
客户端退出。每窗口 64 项待发队列为 WINDOW_INPUT_LOST（12）和 CLOSE 各留一项。
输入超过容量，或焦点应用未就绪时收到文字，桌面暂停该窗口输入并按序通知客户端。
原始队列缺口会取消拖动、菜单与组合，丢弃带标记的事件并暂停前台输入。
终端丢弃未提交的命令，计算器重置表达式。标题栏提示后按 Esc 恢复，恢复键不会传给应用。
桌面以非阻塞方式投递和回收子进程，读取输入时使用短截止时间，避免与客户端互等。
终端关闭输入并排空输出，回收 Shell 后退出。任务栏可以重新创建已退出的客户端。

当前桌面适用 640×480 至 1280×800，更大的模式使用左上区域。默认 1024×768。
最多同时管理八个客户端，包括启动中和待回收的进程。按 Start 或 F1 选择新实例，
Tab 和 Shift+Tab 按槽位顺序切换，Alt+F4 关闭前台应用。应用目录由
`user/desktop/windows.c` 提供。缩放和更多字体仍在路线图中。

## 文件与导航键

窗口 KEY 保留原有编辑动作。Page Up、Page Down、F2、F5 分别映射到
`SCENE_SPECIAL_PAGE_UP`、`SCENE_SPECIAL_PAGE_DOWN`、`SCENE_SPECIAL_RENAME`
和 `SCENE_SPECIAL_REFRESH`。这些值在 Unicode 标量范围以外。旧客户端可忽略。
Files 接收组合文本，在改名等对话框中使用 UTF-8 字节位置和字形格宽编辑。
详情见[文件管理器](../development/user-programs.md)。

## 会话剪贴板

KEY 的 x 携带修饰键位图，Ctrl+A 的 key 为 1。通过 WINDOW_CLIPBOARD（位 1）
订阅复制和粘贴。见 [快捷键](../development/user-programs.md)。

- 桌面按用户操作向焦点窗口发 WINDOW_COPY（13），key 为非零令牌。开始新复制会清除旧值。
  客户端用 `clipboard_reply` 回送 WINDOW_CLIPBOARD_DATA（14），空内容表示拒绝。
  桌面核对来源 PID、令牌和 2 秒截止时间。应用不能主动读取剪贴板。
- 复制应答与 WINDOW_PASTE（15）共用分片格式。key 为令牌，width 为总字节数，
  x 为从零递增的字节偏移，height 为本片有效字节数，y 和 color 为零。
  除尾片外均为 96 字节，text 内无结束符要求。拼接后检查单行 UTF-8，
  拒绝 C0、DEL、C1、U+FFFD 和超过 4095 字节的文本。
- `transfer_append` 返回 0 表示未完、1 表示可用、−1 表示错误。桌面先为整段粘贴
  检查队列空间，空间不足进入输入丢失处理。若复制未结束，粘贴会延后后续按键并继续
  处理 IPC。接收窗口仍有焦点且 PID 一致才发送，复制失败时取消等待中的编辑。

## 文件拖放

- WINDOW_DRAG_SOURCE（4）允许提供路径，WINDOW_DROP_TARGET（8）允许鼠标投放，
  WINDOW_PASTE_FILE（16）配合 WINDOW_CLIPBOARD 接收带版本的剪贴板路径。
- 左键按下仍先发送 CLICK。移动任一轴达到 5 像素后，桌面向有焦点的源窗口发
  WINDOW_DRAG_REQUEST（16），x、y 是按下时的客户区坐标，key 为令牌。
  源用 `drag_reply` 回 WINDOW_DRAG_DATA（17）。响应时限 2 秒。
  使用剪贴板复制文件时回 WINDOW_FILE_DATA（20）。两者沿用文本分片格式，
  每片 y、color 分别为文件系统版本的高、低 32 位，绝对路径最多 1023 个 UTF-8 字节。
- 松开时按窗口栈命中最上层可见客户区，核对源和目标 PID，遮挡不会穿透。
  发 WINDOW_DROP（18），x、y 为落点，width、height 为版本高低位，key 为令牌。
  接着发连续的 WINDOW_DROP_DATA（19），格式同粘贴文本，令牌相同。文件剪贴板
  粘贴给订阅者时两个坐标均为 UINT32_MAX，普通文本订阅者收到路径文本。
- `drop_receive` 返回 1 前不得读取路径。Files 校验版本后显示两条路径，用户确认后
  再通过[条件操作和暂存版本](storage.md)核验。终端仅插入参数，回车时 Shell 会重新解析路径。

## 组合文本

REGISTER 或旧式 OPEN 的 key 位 0（WINDOW_ACCEPT_TEXT）声明接收文本。
未声明时保留普通按键。拼音预编辑和候选面板在桌面进程内，按焦点路由。确认后
发送一个 WINDOW_INSERT（9），text 为带终止零的 UTF-8，最多 84 个有效字节。
终端校验整条消息，拒绝截断、U+FFFD、
控制符和超长提交。成功时在光标处插入，光标、换行与重绘共用 `cell_width` 的
单格或双格宽度。插入失败或超过 4095 字节后，终端显示提示，按 Esc 或 Ctrl+C 清行前禁止提交。
实际运行和画面验收见[构建与运行](../development/build-and-run.md)。
