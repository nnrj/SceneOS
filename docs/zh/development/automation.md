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
