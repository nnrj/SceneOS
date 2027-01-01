# 输入事件接口

当前内核内部 API 声明在 `scene/input.h` 中。
入队、出队和积压快照分别保存并关闭 BSP 中断，完成后恢复原 IF。主队列与内核订阅独立。

- `scene_input_init()` 在输入驱动注册前仅调用一次，准备 64 项静态存储。
- `scene_input_capacity()` 返回当前可容纳的事件总数。
- `scene_input_reserve(minimum)` 在 BSP 普通上下文开启中断时按 64 项向上取整。
  请求超过 `SCENE_INPUT_MAX_CAPACITY`（4,096）、扩容忙或内存不足时可失败，
  未成功的扩容不发布任何新槽位。已排队事件和阻塞等待者保持有效。
- `scene_input_trim()` 仅在普通上下文、队列为空且无扩容时恢复静态容量。
- `scene_input_maintain()` 由启动线程处理积压和空闲回收。预留容量不是永久下限。
- `scene_input_push_key(event)`：校验并加入语义按键事件；参数无效或溢出时返回
  false。
- `scene_input_push_pointer(event)`：加入相对移动、绝对位置、滚轮或按键变化。无效参数、
  空相对事件或队列溢出时返回 false。
- `scene_input_pop(event)`：移除最早事件；队列为空或目标为空时返回 false。
- `scene_input_wait(event)` 是主队列的阻塞替代接口，只能在已初始化、IF 开启
  的工作线程中调用；原子尝试 pop 或等待输入 IRQ 唤醒。无效上下文/空目标返回
  false 且不修改输出，成功返回一个原始事件。取消也返回 false。
- `scene_input_wait_until(event, deadline_ns)` 使用[线程等待](kernel-threads.md)
  的绝对单调纳秒截止时间和结果。只有 `SCENE_WAIT_SATISFIED` 消费事件并写入
  目标。截止时间 0 仍可取得已有事件，超时或取消后到达的事件留在队列中。
- `scene_input_pending()`：返回当前积压事件数。
- `scene_input_dropped()` 返回主队列累计丢失数。`scene_input_event.gap` 标识主队列
  丢失后的首个成功入队事件。独立订阅的副本不带该标记。

每个成功接收的事件都有单调递增 `sequence`、类型和对应 payload。按键 payload 包含
与设备无关的 `scene_key_code`、修饰键位、`pressed` 和 `repeat`。释放事件的
`pressed` 为 false；`repeat` 只对按下事件有意义。键码表示物理按键语义，不是
文本或 Unicode。

指针的 `absolute` 为假时，`delta_x` 和 `delta_y` 是向右、向下为正的相对位移。
为真时两者是 0 到 65535 的归一化位置，左上角的两个零也有效。另有按设备步数
计的 `wheel_delta`（向上为正）和 `horizontal_delta`（向右为正）。`buttons` 和
`changed_buttons` 的位 0 至 4 分别对应左键、右键、中键、侧键和附加键。
PS/2 的 ID 0 无滚轮，ID 3 提供纵向滚动，ID 4 支持双轴滚动和全部五键。缩放、加速度和
滚动策略由消费者决定。

PS/2 相关头文件暴露初始化接口和诊断用接收计数。应用与未来驱动应消费输入
事件，而不是依赖 PS/2 扫描码或数据包。这些接口尚未稳定，可与仓库内所有调用
者一同演进。

`scene_ps2_mouse_init()` 仅用于 IF 关闭的启动阶段，重复初始化或已启用中断时
返回 false。它探测滚轮并选择实际包长；未知 ID 或通信失败不降级猜测。
`scene_ps2_mouse_has_wheel()` 表示 ID 为 3 或 4，`scene_ps2_mouse_has_extra_buttons()`
表示 ID 为 4。两者在成功初始化前均为 false。
`scene_ps2_mouse_packets()` 统计完整且未溢出的包，包括未入队的无变化包。
`scene_ps2_device_command()` 和 `scene_ps2_device_read(device, value)` 同样要求
IF 关闭；错误设备、空读取目标或超时会失败，失败读取不修改输出。它们不是可在
运行期并发调用的事务 API。队列丢失时按钮快照仍更新，变化掩码不补发丢失事件。

键盘专用的 `scene_ps2_keyboard_service()` 由启动线程推进指示灯事务。
`scene_ps2_keyboard_leds(mask)` 仅在设备已确认最新状态时返回 true，并按位 0、1、2
输出 Scroll、Num 和 Caps Lock。失败保持输出不变。IRQ1 独占运行期应答读取。

## 多消费者订阅

- `scene_input_subscribe(mask, capacity)` 在 IF 开启的 BSP 普通上下文创建独立环形队列，
  返回非零且不复用的句柄。掩码为 SCENE_INPUT_KEYS、SCENE_INPUT_POINTERS 或
  SCENE_INPUT_ALL。最多八个订阅，各 1 至 4,096 项。非法参数、满额或分配失败返回 0。
- `scene_input_read(id, event)` 尝试取最早副本。`scene_input_read_until(id, event, deadline_ns)`
  在工作线程中等待，截止、取消和输出规则同主队列。共用句柄会竞争该队列，
  各自订阅才会得到各自的副本。订阅时不回放已有事件。
- `scene_input_backlog(id, out)` 读取 capacity、pending 和 dropped 快照。
  `scene_input_unsubscribe(id)` 在 BSP 普通上下文关闭，丢弃未读副本，唤醒等待者。
  关闭前未取到事件的等待返回 CANCELLED，已超时或取消的保留原结果。失效句柄
  返回 false，阻塞调用返回 INVALID。
- 同一次发布的所有副本共用序列号，过滤后可以有间隔。每个队列独立丢弃溢出的
  新副本。push 返回值和 `scene_input_dropped()` 只反映主队列。至少一个队列接收
  时才消耗序列号。订阅限内核，不改变用户态桌面权限。

## 按键到文本

内核的 `scene_text_input_translate(layout, input, text)` 把按下事件转换为至多
一个 `scene_text_event`，复制 `source_sequence` 和 `repeat`，写入 `codepoint`。
释放、控制键、空参数、无效布局或无法生成符号时返回 false，输出保持不变。
消费者按需转换，不向队列回写。带组合状态的桌面使用以下共享接口。

- `scene/keys.h` 保存物理键位和修饰键位。单独按右 Alt 时同时设置 ALT 和
  ALTGR。左右 Alt 同时按住只设置 ALT。Ctrl、普通 Alt 和未知修饰位抑制文本。
- `scene/keymap.h` 的 `scene_key_symbol(layout, key, modifiers)` 返回首个符号
  或 0。布局有 US、INTL、DE 和 AR。拉丁字母大小写使用 Shift 与 Caps Lock 异或。
  AR 组合键用 `scene_compose_key` 获取两个标量，B、Shift+B、Shift+G、Shift+T
  分别返回 U+0644 后接 U+0627、U+0622、U+0623、U+0625。
- 修饰位 7（SCENE_KEY_MODIFIER_SUPER）表示至少一侧 Win 键按下。
  LEFT_SUPER、RIGHT_SUPER、MENU 追加在 KP_ENTER 后，原编号不变。
  PS/2 使用 E0 5B、E0 5C、E0 5D，USB 使用修饰位 3、7 和键用途 0x65。
  桌面在单独的 Win 键松开时打开开始菜单，发生组合按键、按下鼠标或输入缺口则取消。
- 修饰位 5 和 6 表示 Num Lock、Scroll Lock。新键码均追加在 ISO_102 后。
  `scene_key_action(key, modifiers)` 把小键盘回车和导航转换成编辑键，数字模式保留原键。
  数字模式下小数点在 DE 为逗号，其他布局为句点。
- `scene_compose_key(state, key, modifiers, repeat, output)` 接受按下事件，
  返回写入的标量个数 0 至 2。调用方初始化 layout 和零值 accent，准备两个
  `uint32_t` 槽位。死键等待后继，空格或再次按同一键提交字面重音。无法合成时
  保留两个符号。Esc 或退格取消，焦点或布局变化由调用者清空状态。
- `scene/utf8.h` 的 `scene_text_input_encode_utf8(codepoint, buffer, capacity)`
  写入最短 UTF-8 编码，返回 1 至 4。无效标量、空指针或空间不足返回 0 且不写入。
  不追加终止字节。U+0000 编码为一个零字节。
- `scene_utf8_feed(stream, byte, out)` 向零初始化的解码器输入一个字节，返回
  0 至 2 个标量。非法前缀产生 U+FFFD，当前字节重新按起始字节处理。
  `scene_utf8_finish(stream, out)` 在流结束时为截断的前缀补一个 U+FFFD。
  解码器和两个输出槽位须有效，跨读取保留状态。

编码范围见 [RFC 3629 §3](https://www.rfc-editor.org/rfc/rfc3629#section-3)。
[桌面](desktop.md)管理布局和焦点，图形终端与 Files 按扩展字素簇编辑。

`user/include/unicode.h` 提供 Unicode 16 [扩展字素簇](https://www.unicode.org/reports/tr29/tr29-45.html)
分段。`grapheme_step` 输入一个标量，返回该标量之前是否为边界。段首状态清零。
`grapheme_next` 从边界计算下一簇长度，`grapheme_previous` 返回前一簇起点，
`grapheme_ceil` 将拼接后的光标调整到不小于目标位置的第一个边界。索引以标量计。
`unicode_nfc` 写入独立缓冲区，返回标量数。非法标量或分解空间不足返回 SIZE_MAX，
此时丢弃输出。使用[规范分解、排序和重组](https://www.unicode.org/reports/tr15/tr15-56.html)
以及[韩文算法](https://www.unicode.org/versions/Unicode16.0.0/core-spec/chapter-3/)。

`cells_init` 加载基本平面宽度与 `/share/upper.bin` 索引，合成器用 `cells_load`
还读取点阵。SG01 四字节标识之后是小端 uint32 记录数，范围 1 至 24576。
每项是一个小端 uint32，高 31 位为严格递增的补充平面标量，最低位为格宽减一。
全部索引之后按相同顺序存放 32 字节槽，16 行，每行一或两字节，高位在左，短槽末尾补零。
加载时校验标识、数量、顺序、范围与总长度。点阵和测试字形来源见[授权说明](../../../THIRD_PARTY.md)。

`user/include/pinyin.h` 仅在用户态使用。`pinyin_init` 在字宽加载后校验 PY01
索引，按小端序读取 16 字节头、定长 16 字节音节记录和 16 位候选码点。
同时校验 `/share/words.bin` 的 PW01 标识、小端 uint32 记录数（1 到 50000）和总长度。
每项 32 字节，依次为含终止符的 21 字节小写拼写、3 个字节的递增分音偏移、4 个小端
uint16 汉字，空位补零。对未选部分的每个前缀二分查找，再过滤显式分音。最多 32 项，
当前词典最长列表 26 项。选词与选字共用组合状态，最后一次选择才触发整串提交。
`pinyin_key` 和 `pinyin_click` 返回是否消费事件，输出缓冲区至少 IME_OUTPUT
字节。输出非空表示一次完整提交。`pinyin_cancel` 清空当前组合并保留启用状态。
