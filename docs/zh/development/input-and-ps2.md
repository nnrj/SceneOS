# 输入核心与 PS/2 设备

输入核心把设备原始字节与使用者分离。`input.c` 用 64 个静态槽位启动，
维护已用 FIFO 和空闲链表。键盘 IRQ1 与鼠标 IRQ12 在 BSP 上串行入队。
取出事件后槽位立即可复用。满时丢弃新事件并增加计数，保留在队事件及其序列号。

达到 75% 容量后记录压力，即使消费者随后取空，启动线程下次维护仍会尝试倍增容量。
上限 4,096 项，用来限制持续设备流量占用的堆空间。堆分配和新槽位链接在普通上下文完成。
全部准备好后才关中断把新链表接到当前空闲链表，不移动旧事件。分配失败则释放整批私有块。
IRQ 不申请内存，维护前的突发输入仍可能溢出。空队列保持 100 个 PIT tick 后归还扩展块。

`smoke --thread-wait` 在消费者阻塞期间扩容，检查键鼠 IRQ 唤醒和七项交付零丢失。
随后用页映射冲突验证部分分配回滚，混合按键和指针填满上限，验证多出的一个事件
只计一次丢失、出队后能再入队、安静后堆、页表和物理页恢复。

主队列保留给受权桌面。BSP 的[内核订阅](../api/input-events.md)可单独选择键盘、
指针或两者。IRQ 为每个匹配队列复制一次，独立唤醒和计数。订阅先在普通上下文
分配存储，再关中断发布。等待队列地址固定，阻塞线程在关中断的条件回调中核对
句柄，避免关闭后误读复用的队列。普通桌面用 INPUT_RAW 消费主队列，负责焦点路由。
当前依赖 BSP 中断串行化，跨 CPU 并行发布仍待实现。

`smoke --thread-wait` 比较两个工作线程实际收到的七个序号，用两个慢读者检验
设备过滤及溢出。另测关闭前已通知和未通知的等待者、复用、超时、满额回滚、
主队列满时仍然投递及最终内存归还。`--thread-preempt` 验证忙线程运行中主队列
和键盘订阅均能取得同一按键的按下和释放。

i8042 驱动在配置期间禁用第一端口、清理陈旧输出，启用第一端口中断与翻译、
开启键盘扫描，然后通过核心 IRQ 注册表附着 IRQ1。所有轮询都有上限，失败时
退出初始化而不会永久卡死。中断 handler 每次最多读取 16 个键盘字节，跳过辅助
设备数据，解码常用 Set 1 与扩展键，维护左右修饰键和 Caps Lock，并发布按下、
释放与重复事件。

按键事件只保存物理键位与当时的修饰键。右 Alt 独立标记为 AltGr，支持 ISO 额外键。
`common/text` 提供内核与桌面共用的无状态符号查询及可选组合器。默认 US 保留
原行为。F8 或点击任务栏布局按钮循环切换 US、INTL、DE 和 AR。INTL 支持单引号、
双引号、反引号、波浪号和抑扬符死键。DE 使用 QWERTZ、变音字母及 AltGr 层。
例如 INTL 单引号再按 E 得到 é，DE 右 Alt 加 E 得到 €。组合中的重音会在任务栏
显示。切换焦点、布局或发现队列丢失会清空状态。具体键位以表为准，可参考
[德语布局](https://learn.microsoft.com/en-us/globalization/keyboards/kbdgr)和
[美式国际布局](https://learn.microsoft.com/en-us/globalization/keyboards/kbdusx)。

`scene_text_input_translate` 供内核调用者逐键查询，保留序列号与重复标志。
普通桌面从受权 INPUT_RAW 取得按键，用户态组合后向焦点窗口路由。图形终端按 Unicode
扩展字素簇编辑，使用 [UTF-8](https://www.rfc-editor.org/rfc/rfc3629) 与管道和窗口通信。
流式解码器跨读取保留前缀，非法或截断序列显示替代符。桌面优先使用轮廓字形，
其余字符查只读点阵。基本平面有 57086 个点阵，补充平面
1 至 3 有 19572 个印刷字形。未覆盖的补充码位占一格，显示方框。
终端保留管道分片之间的字素状态，跨行时将组合整体移到下一行。Files 的编辑、
截断与分页遵循相同边界。绘制时使用 NFC 副本，组合剩余的非间距标记。
单个组合超过 23 个标量或 32 格时显示替代符。分段和原文保留不受此上限影响。
连接符串中的图形仍分开绘制。

### 桌面字形和灰度覆盖

`user/graphics/outline.c` 从只读的 `/share/fonts/outline.bin` 读取 22348 个
轮廓字形，覆盖拉丁字母、常用汉字、假名等。SOF1 索引使用小端点序号，重复偏移
表示回退。每个点的横纵坐标各占七位，另外两位标记二次曲线控制点和轮廓终点。
合成器按目标字格绘制，每像素使用八条子扫描线，以非零环绕规则计算覆盖率。
缓存只保存覆盖率，深浅主题、选区与透明层共用。位图继续承担补充平面和阿拉伯连写。

`python tools/text_assets.py` 离线校验资源，`python tools/outline_check.py`
检查轮廓边界和混排灰度。普通启动的 `smoke --desktop` 和 `--phrases`
对比 QEMU 像素与独立的宿主曲线求值结果。检查 `desktop-pinyin.png` 和
`desktop-phrases.png` 中的字号、边缘、字间距和光标。生成与授权见
[第三方说明](../../../THIRD_PARTY.md#desktop-outlines)。

### 双向文字和阿拉伯连写

AR 采用 [Arabic 101 的基础和 Shift 键位](https://kbdlayout.info/KBDA1/overview%2Btext)。
例如 US 下输入 `echo `，按三次 F8，再按 S、B、L 输入 سلام。B 插入两个普通字母，
可分别编辑。未接收文本的窗口沿用 US 快捷键。设置支持选择和保存 AR。

`bidi_resolve` 按 [UAX #9](https://www.unicode.org/reports/tr9/) 解析单段单行，
支持自动方向或指定方向，上限 192 个标量。终端和 Files 在每个可见行用字素簇首码位
作为方向代表，按字素簇移动和删除。终端、路径和编辑框以左到右为基准，
预览按每行首个强方向选择。显式方向控制符显示名称框，排序时视为中性。
方向变化处，插入点跟随后一个逻辑簇的起点，行末跟随前一个簇的终点。

根据 [Unicode 16 第 9 章](https://www.unicode.org/versions/Unicode16.0.0/core-spec/chapter-9/)
为 76 个有点阵形式的字母选形。支持透明标记、ZWJ、ZWNJ 和四种常用的 Lam-Alef 合字。
合字保留两格。原始字节用于管道、剪贴板和文件。当前是逐行定宽排版，
跨软换行的段落、其他复杂文字的连写及高级字体定位仍有限制。

### 码位输入

Ctrl+Shift+U 清除当前死键与拼音组合，保留所选布局和输入模式。使用美式物理键位
或数字小键盘输入十六进制。支持退格修改、Esc 取消、点击预览或 Enter、空格提交。
拒绝过长、非十六进制、代理码位、超出 U+10FFFF、C0/C1、DEL 及解码器保留的
U+FFFD。变更焦点、布局、切换拼音、点击面板外或输入丢失都会取消预编辑。
详见[输入接口](../api/input-events.md)。

### 离线拼音

在终端先输入 `echo `（含空格），按 F9，输入 `nihao`，按两次空格选出“你好”，
再按 Enter 执行。F9、Ctrl+空格或任务栏 Pinyin 按钮切换拼音。PIN 模式使用
美式物理键位，输入小写无声调拼音，用 v 代替 ü，单引号强制分音，例如 `xi'an`。
每次最多 28 个字母和分隔符。完整拼写按最少音节切分，同数时优先较长首音节。
未拼完整时保留最长可用首音节。单字按读音频率及来源排序。

上排是 48,068 个二至四字词中的匹配项。对未输入完成的字符串也匹配已拼好的前缀，
首选消费字母最多的拼写，同拼写按词频降序排列。单引号必须对应词内或词尾音节边界。
蓝色表示用尽当前拼写，深色表示还可接着选。用 6 到 8 或鼠标左键选词，
Page Up、Page Down 或上排左右按钮独立翻页。比如输入 `nihaoshijie`，按 6 选“你好”，
再按 6 选“世界”。也可交替选字和词。词频固定，完全离线。

下排单字每页五项。空格选首项，1 到 5 或左键选对应项，减号、等号、方向键或左右按钮翻页。
退格先按选择顺序逐次撤销整词或单字，再删拼写。Enter 提交已选文字和余下的字母，Esc 取消。更换焦点、
鼠标在面板外按下左键、切换布局或检测到丢失事件都会取消预编辑。终端在完整提交后才
更新编辑行。计数器继续接收普通按键。资源来源见[第三方说明](../../../THIRD_PARTY.md)。

### 键盘特殊序列和指示灯

键盘协议层按 [Set 1 扫描码表](https://wiki.osdev.org/PS/2_Keyboard) 跨 IRQ 保存
前缀。完整 Pause 的六个字节产生一次按下和一次合成释放，不改 Ctrl 或 Num Lock。
前缀中断时重新检查当前字节。Print Screen 忽略附带的伪 Shift，保留真实修饰键。
小键盘保留独立键位，Num Lock 与 Shift 异或决定数字或导航。普通桌面按
`--desktop` 脚本实测输入 10 和左移插入数字。

Caps、Num、Scroll Lock 首次按下才更新逻辑状态。启动线程每轮至多写一个字节，
控制器忙时稍后再试。发送 0xED 并等 IRQ1 确认，再发送冻结的三位掩码并等第二次确认。
期间到达的普通按键继续解码。若灯态改变则完成本轮后发送新值。收到 RESEND
只重发当前字节，每字节至多三次发送。单步等待达到十个 PIT tick 或重发耗尽后
停止更新指示灯，保留按键解码。参见 [QEMU 的 PS/2 设备](https://github.com/qemu/qemu/blob/master/hw/input/ps2.c)。
尚无热插拔恢复或多键盘聚合。

共享控制器层启用 i8042 双端口，并校验命令响应是否来自指定设备。命令及数据
轮询只用于 IF 关闭的启动初始化；IF 开启时调用会失败，避免与 IRQ 抢读响应。
这不是完整运行期事务接口，调用方不能仅通过手动关闭 IF 就把它用于运行期。
启动期仍会丢弃来自另一端口的陈旧输出，不提供并发事务或热插拔恢复。

鼠标先恢复默认配置并停流，再按 200、100、80 的采样率序列探测 IntelliMouse，
查询设备 ID。若返回 3，普通启动再发送 200、200、80 并重新查询。按最后的
ID 选择包长，0 使用三字节，3 和 4 使用四字节。流程及字段依据
[Microsoft 的 PS/2 鼠标协议说明](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/keyboard-and-mouse-hid-client-drivers#activating-buttons-4-5-and-wheel-on-ps2-mice)。
每个命令和参数都要求 ACK；控制器保留最多三次 RESEND 尝试。未知 ID、超时或
命令失败会使初始化失败，不猜测包长。只在协议确定、IRQ12 注册后开启流模式。

独立协议解码器跨 IRQ 保存部分包，只在包头检查同步位，丢弃溢出包并保留之前的
按键状态。X/Y 按包头符号位和数据字节组成的九位值解析，Y 转为向下为正。
ID 3 的第四字节是完整八位有符号滚轮值。ID 4 的普通包使用有符号低四位表示
纵向步数，位 4、5 表示两个侧键。第四字节高两位为 01 或 10 时，低六位分别表示
有符号水平或纵向步数，此时保留上次侧键状态。高两位为 11 的保留包整包丢弃。
滚轮事件向上或向右为正。水平滚动和侧键同时变化时，设备可能未上报侧键变化，
下一个普通包才能校正。见 [QEMU PS/2 实现](https://github.com/qemu/qemu/blob/master/hw/input/ps2.c)
和 [Linux Explorer 报文解码](https://github.com/torvalds/linux/blob/master/drivers/input/mouse/psmouse-base.c)。

无变化包计入接收包数但不入队。队列满仍更新设备当前按钮状态，消费者应结合丢失计数恢复。
[USB 坐标板](usb.md)支持绝对坐标。PS/2 丢字节后的完整重同步仍待实现。

执行 `python tools/scenectl.py smoke --keyboard --timeout 15` 会构建自测内核，
用 QMP 逐步注入 A、Pause、Print Screen、三个锁定键和小键盘键。检查 IRQ1
交付、按下与释放、修饰位、符号和灯态命令确认。另验不完整前缀、重复按下、
扩展键中插入确认字节、控制器忙、重发和超时。灯态确认仅来自虚拟设备。

执行 `python tools/scenectl.py smoke --mouse --timeout 10` 可注入相对移动，验证
控制器第二端口、IRQ12 路由、数据包解码和指针事件整条链路。

以下命令覆盖五键、滚轮及三字节兼容路径。

```powershell
python tools/scenectl.py smoke --mouse-explorer --timeout 15
python tools/scenectl.py smoke --mouse-wheel --timeout 15
python tools/scenectl.py smoke --mouse-wheel --pic --timeout 15
python tools/scenectl.py smoke --mouse-basic --timeout 15
python tools/scenectl.py smoke --mouse-basic --pic --timeout 15
python tools/scenectl.py smoke --preset release --mouse-wheel --timeout 15
```

三种自测都验证逐步协商失败、ID 回退、未知 ID、九位 X/Y 和第四字节全值域、
五键转换、部分包及溢出。按就绪标记注入移动和三键按下/释放。基础模式要求 7 项，
仅探测 ID 3 的 `--mouse-wheel` 再检查双向滚动，共 9 项。默认探测的
`--mouse-explorer` 要求 ID 4，经 [QMP](https://github.com/qemu/qemu/blob/master/qapi/ui.json)
加入两侧键按下/释放及按住侧键的左右滚动，共 15 项，逐项核对且零丢失。HMP `mouse_move`
的 dz 正值表示向上，与 PS/2 线上的滚轮字节方向相反，参见
[QEMU HMP 实现](https://github.com/qemu/qemu/blob/master/ui/ui-hmp-cmds.c)。
`--mouse-basic` 跳过协商且要求查询结果为 ID 0，用于全新 QEMU 的兼容路径，
不会把已经处于四字节模式的设备强行当作三字节。无滚轮设备拒绝切换的回退由
脚本化传输测试覆盖；这不等于真机验证。普通构建默认探测滚轮，关闭所有自测。

文本路径验收：

```powershell
python tools/scenectl.py smoke --text-input --timeout 15
python tools/scenectl.py smoke --text-input --pic --timeout 15
python tools/scenectl.py smoke --text-input --tsc-clock --timeout 15
python tools/scenectl.py smoke --preset release --text-input --timeout 15
```

独立自测编译单元先检查全部字母与修饰键组合、符号/Caps、重复、非文本按键及
无效参数不修改输出，再检查 UTF-8 的长度边界、中文/补充平面值、代理码点和
短缓冲区。全量往返 Unicode 标量，检查非法前缀恢复、死键和 AltGr。随后通过 [QEMU Monitor](https://www.qemu.org/docs/master/system/monitor.html)
依次注入 16 组按键，包括右 Alt、左右 Shift、Caps Lock 开关、Ctrl/Alt 组合、空格、
回车、退格和扩展方向键。每组必须完成全部按下/释放，再发布下一组等待标记；
脚本按完整串口行匹配标记后发送下一条命令，避免步骤 1 与 10 误匹配。

测试要求最终文本为 `aAAa!b Z`，恰好八个文本事件、来源序列正确、原始事件
有序且无丢失。IRQ/设备驱动仍只发布原始事件；测试作为消费者调用转换器。
未达到标记、内核故障、进程提前退出或超时均失败，并清理本次启动的 QEMU。
普通构建使用[桌面输入接口](../api/desktop.md)。用 `smoke --desktop` 验证
可见指针、任务栏切换、重音编辑、管道回显、德语 `zyü€`、拼音翻页、恢复选择、
键鼠选字、中文编辑及回显、取消和焦点隔离。`--programs` 通过实际索引遍历所有
候选，并检查长度上限、含 ü 的拼写和字母原样提交。

工作线程可用 `scene_input_wait()` 或带单调截止时间的 `scene_input_wait_until()`。
两者通过等待队列原子检查主队列或阻塞。成功的输入 IRQ 入队将等待者标记 READY，
中断本身不切栈。`smoke --thread-wait --timeout 15` 验证线程先 BLOCKED 再
由键盘/鼠标 IRQ 唤醒，详见[BSP 内核线程](kernel-threads.md)。
