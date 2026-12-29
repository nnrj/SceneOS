# SceneOS 自动化操作协议

[运行 aid](../development/automation.md) · [JSON Schema](../../scene.ai-1.schema.json) · [服务请求](process.md)

## 传输与校验

内核把启动的 `/bin/aid` 登记为 2 号服务。程序引入 `<automation.h>` 并链接
`user/libc/automation.c`，调用 `ai_request(message, size, reply, deadline)`。
为带 NUL 结尾的应答准备 2049 字节。返回值为传输字节数或负的通信错误。
发送者 PID、令牌、绝对单调纳秒截止时间均由 46 号调用提供，JSON 字段不能指定身份或授予权限。

`scene.ai/1` 是 1.0 前的实验契约。一问一答，各 1 至 2048 字节 UTF-8，无 BOM 和末尾 NUL。
采用 [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html) 子集，可使用最多三层对象、
总计 31 个成员、不含 U+0000 的字符串、布尔值及不超过 2^64−1 的无符号十进制整数。
拒绝数组、null、带符号或小数的数字、未配对代理项、非法 UTF-8、解码后重复的键、
未知字段和尾部非空白。先检查传输格式，再应用 [2020-12 模式](https://json-schema.org/draft/2020-12/json-schema-validation)。
根模式校验请求，`#/$defs/reply` 校验应答，成功结果按对应的 `<action>.result` 校验。

```json
{
  "protocol": "scene.ai/1",
  "request_id": "example-1",
  "action": "fs.copy",
  "arguments": {"source": "/data/a.txt", "destination": "/data/b.txt"},
  "options": {"overwrite": false, "dry_run": true}
}
```

```json
{"protocol":"scene.ai/1","request_id":"example-1","ok":true,"result":{"created":false,"confirmation_required":true,"bytes":6}}
```

`request_id` 长 1 至 40 个 ASCII 字母、数字、下划线或连字符。
错误返回 `ok:false` 和 `error` 字符串，省略 `result`。无法解码文档或 ID 时返回空 ID。
模式文件列出了错误枚举。

## 操作与权限范围

所有客户端均可请求下列受限读取和预览。每次创建文件或启动应用均需单独批准。
权限适用于网关，当前原生应用仍能直接调用 VFS。

| 操作 | 能力 | 必填参数 | 结果与限制 |
| --- | --- | --- | --- |
| system.info | system.read | {} | uptime_ns 和可调度 cpu_mask |
| system.propose | intent.classify | text | 仅返回 action、app、operands、score、margin，不提交操作 |
| system.calculate | math.evaluate | expression | calc 计算的十进制字符串 value，失败返回 invalid_expression |
| process.info | process.self | {} | 活动请求的调用方 pid 和当前 parent |
| network.info | network.status | {} | netd 的 link 与 IPv4 configured 布尔值，未启动返回 unavailable |
| window.list | window.read | {} | 就绪窗口的 visible 和 minimized 数量，串口返回 unavailable |
| fs.stat | fs.metadata | path | 文件或目录 type 和 bytes |
| fs.copy | fs.create | source、destination | created、confirmation_required、bytes，仅限新文件 |
| window.open | window.launch | app | started、confirmation_required，启动后返回 pid，限 Calculator、Counter、Files |
| system.audit | audit.self | id | 当前调用方对应 ID 最近保留的事件，缺失返回 not_found |

仅 fs.copy 和 window.open 接受 `options`。可选的 `dry_run` 默认为 false。
为 true 时检查参数和策略，不提交、不预留空间、不弹窗。只有 fs.copy 允许 `overwrite`，且必须为 false。
读取限 /share 与 /data 的子路径，写入限 /data 的子路径。
绝对路径含分隔符最多 64 字节。每段允许 ASCII 字母、数字、下划线、连字符及内部的点。
拒绝隐藏名、空段、点路径穿越、带波浪线的别名和数据盘根目录的 SCENE.CFG 及 SCENE.TMP。
越界返回 `scope_denied`。仍按 FAT 规则比较文件名。没有任意可执行文件、Shell 字符串、
删除、按键注入或自批字段。

提案 text 限 1 至 256 个 UTF-8 字节。模型只返回十类意图编号之一和整数分数。
网关映射为系统、进程、网络或窗口概况、计算、文件元数据、复制及三种应用启动。
app 仅在 window.open 时有值。operands 分别为零、一个表达式或路径、两条路径。
score 和 margin 是千分制相似度与领先分差，最低分别为 470 和 110。拒识返回
`unknown_intent`，模型缺失返回 `unavailable`，模型调用最多一秒。提案无权携带
操作参数、确认或权限。审计省略短语。发起实际操作要重新通过校验和确认。

## 确认、重试与审计

显示权限持有者展示内核提供的 PID、请求 ID、完整路径与字节数或应用名。
画面呈现且输入队列排空后，才允许新输入批准。桌面和网关用一次性令牌关联决定。
同时仅允许一个确认，最长 30 秒，调用方截止更早时以调用方为准。等待期间其他进程仍可读取。
无桌面、拒绝、另一个确认和到期分别返回 `confirmation_unavailable`、`denied`、`busy`、`timeout`。
通信可能先超时。批准后网关重新检查等待中的 PID。复制使用原文件系统修订号、
稳定源文件、跟踪修订号的私有暂存文件和独占发布。并发修改可返回 `changed`。
分块间检查取消。超时无法撤销已完成的发布和进程创建。
`outcome_unknown` 表示启动应答丢失，换 ID 前先查历史。

以同一 PID、同一 ID 和完全相同的字节重试，可得到缓存应答。
已保留的合法请求换内容返回 `id_conflict`，正在清理返回 `busy`。
48 个应答槽可淘汰旧读取、预览和失败记录。成功变更及结果未知的启动保留至调用方退出，
每个活跃调用方最多 16 个。容量用尽在执行前返回 `receipts_full`。
预览后使用新 ID 提交。不同进程和跨重启不保证去重。

128 项私有内存环记录序号、完成时间 time_ns、PID、已校验 ID、操作、能力、受限路径或应用名、
目标、预览、决策、结果与送达状态。省略文件内容、表达式和原始请求。
自查不能读取其他进程记录。调用方退出后仍可在登记的桌面按 F10 浏览保留项。
非法或过长字段可留空。历史仅保留在本次启动的内存中，暂未实现持久审计与多用户隔离。

