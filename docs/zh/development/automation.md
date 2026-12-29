# 用户态自动化和桌面确认

在项目根目录执行 `.\run.ps1`。桌面 Terminal 和 `.\run.ps1 --console` 都能调用
启动时登记的用户态服务 `aid`。无需网络。在 SceneOS 的 Shell 里输入以下命令。

```sh
ai info
ai self
ai --audit calc '(1+2)*7'
ai net
echo hello >/data/a.txt
ai stat /data/a.txt
ai preview /data/a.txt /data/b.txt
ai copy /data/a.txt /data/b.txt
cat /data/b.txt
ai windows
ai open Calculator
```

使用新的目标文件名。复制和启动应用时，核对全屏确认页上的调用者 PID、请求编号、
完整路径或应用名。绿色按钮可用后按 Ctrl+Enter 或点击 Allow。Esc 或 Deny 拒绝。
普通回车不会批准。串口模式没有桌面，变更请求会被拒绝。
`ai --timeout 3 copy /data/a.txt /data/new` 可检查三秒截止。可选秒数为 1 到 60，
默认 35。桌面确认最多等待 30 秒。系统未启用网络时 `ai net` 会返回 unavailable。

按 F10 打开本次启动的审计记录。上下键切换，Home 回到最新一项，Esc 退出。
`--audit` 在同一客户端进程内追加一次自查。每次运行命令会启动新的 PID。
应用可通过 [JSON 接口](../api/ai-operation-protocol.md) 指定 ID 并在同一进程中重试。
`ai request` 读取一条消息直到 EOF，也可用重定向。退出码 0 表示成功，
1 表示服务返回操作错误，2 表示用法、输入长度或通信错误。

```sh
echo '{"protocol":"scene.ai/1","request_id":"n1","action":"system.info","arguments":{}}' | ai request
```

## 离线意图识别

```sh
ai suggest '帮忙计算一下'
ai ask '帮忙计算一下' '6*7'
ai ask '查看网络状态'
ai ask '复制文件' /data/a.txt /data/c.txt
ai ask calculator
```

`suggest` 只取提案。`ask` 先提案，再用独立的操作 ID 和命令行参数调用同一网关。
表达式和文件路径必须单独提供，不从句子提取。模型只能收到短语。文件复制和启动应用
照常要求桌面确认。未知输入返回 `unknown_intent`，可改用明确命令。参数数量不匹配时
客户端退出码为 2。两个阶段共用同一截止时间。

`tools/intent_model.py` 用仓库中的 180 条中英文训练样本生成确定性加权近邻索引。
构建只读本地文件，不联网。特征为英文词、汉字及连续汉字二元组，按样本频率降权。
每个类别取加权 Dice 相似度最高的一条，分数为千分制。最高分低于 470、与次优类别
分差低于 110、遇否定或受限词、超过 128 个特征均拒绝。该分类器仅支持上述操作范围，
分数不表示真实概率。用户输入和路径不会写入训练集。

运行 `python tools/intent_model.py` 检查独立的 69 条留出样本。验收要求 40 条支持请求
至少识别九成，无误路由，29 条拒绝样本全部拒绝。首版识别 37/40，三条漏识别为
“check cpu uptime”“系统开机时间”“帮我复制一下文件”。29/29 条拒绝样本通过。
样本量有限，新措辞仍有误判风险。Shell 专项逐条比较客体与宿主的类别、分数和分差，
还会以相对路径组件启动受限进程，检查重定向、文件、硬件、进程创建和主动通信均被拒绝。
桌面专项经 `ai ask calculator` 提案、人工确认、计算、回收，另验串口中文计算与拒绝。

## 验收

```powershell
python tools/scenectl.py smoke --shell --cpus 8
python tools/scenectl.py smoke --console --net
python tools/scenectl.py smoke --automation --cpus 2 --lapic-scheduler
python tools/scenectl.py smoke --preset release --automation --usb --pic --tsc-clock
```

- Shell 用真实请求验证冒名进程、伪造关停、畸形编码、重复键、数值边界、身份、
  路径范围、结果去重、审计隔离、管道和无桌面拒绝。退出时检查服务撤销与 slab 回收。
- 串口用独立终端核对 JSON 计算和真实网络配置状态。
- 图形专项使用普通镜像。QEMU 输入触发文件复制的拒绝与批准、超时、F10 历史、
  Calculator 启动、计算和关闭。按像素核对路径、选择、结果。关机后从宿主读取一次性盘，
  核对文件树、应答内容、FAT 镜像和日志，排除超时写入与残留暂存文件。
  支持 PNG 的 QEMU 还会保留 `build/<preset>/desktop-review.png`。

操作网关与桌面通过私有服务请求通信。每次桌面 RPC 限时 500 毫秒，等待人工决定时
每 50 毫秒轮询一次。等待期间仍可处理只读请求。文件复制和同步下游 RPC 会短时占用网关。
审计暂存于内存，未覆盖跨启动追溯、恶意客户端持续占用或物理机测试。
