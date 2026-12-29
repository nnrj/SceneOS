# 网卡、IPv4 和隔离对端验收

```powershell
.\run.ps1 --net
.\run.ps1 --net e1000 --console
python tools/scenectl.py smoke --network --cpus 4 --virtio-disk --lapic-scheduler
python tools/scenectl.py smoke --network --net e1000 --pic --tsc-clock --pci-ports --preset release
python tools/scenectl.py smoke --desktop --net --cpus 2
python tools/scenectl.py smoke --headless --net e1000
```

默认不启用网络。`run --net` 使用 QEMU 用户模式网络，默认 virtio-net，无主机端口转发。
客户端可以向外发包。串口和图形终端均可使用[网络命令与接口](../api/network.md)。
`image --net` 写入相同启动参数，虚拟机还需自行提供匹配的 PCI 网卡。

- `net info` 查看链路、地址、网关、DNS 和计数。等待地址从 0.0.0.0 变为租约地址。
- `net resolve example.org` 查询 IPv4 地址。`net ping` 和 `net send` 也接受主机名。
- `net ping 10.0.2.15` 测试 QEMU 默认租约地址的本地回显。外部 ICMP 受用户网络后端限制。
- `net send 192.0.2.10 9000 "hello there"` 向指定 UDP 对端发送。请替换为自己控制的对端。
- `net listen 9000` 最多等待五秒并原样写出一个报文，可重定向输出。外部发起的连接需要独立配置网络。

## 实现和边界

两个驱动共用 PCI 设备认领、寄存器映射、DMA 和释放规则。现代 1af4:1041 使用一对
split virtqueue，无卸载、无合并，接收和发送各至多 32 个描述符。MSI-X 计数，事件循环
主动检查完成项。强制 PIC 时轮询。未协商合并时每次只返回一个缓冲区，本地 QEMU
11.0.50 实测把接收计数留为 0，兼容 0 或 1，帧长和索引仍需合法。
8086:100e 使用寄存器 BAR0 和两个 32 项传统描述符环，屏蔽 INTx 并轮询。
服务退出时先复位并停止总线主控再释放 DMA，无法证明已停机时保留资源。

`netd` 在 BSP 上运行。每轮最多取 32 帧和 8 次服务请求，空闲时等待请求或短时限。
DHCPv4 支持直接服务器、重试、单播续租、广播重绑定、NAK 和租约到期清理。
采用 16 项 ARP 缓存、直连子网与一条默认路由。入站回显需要解析下一跳时最多暂存
4 个答复。IPv4 固定 20 字节首部，MTU 1500，拒绝分片，校验 IP、ICMP 和非零 UDP
校验和。此阶段无 VLAN、IPv6、DHCP 中继或地址冲突检测。尚未验证物理网卡。

`run --net` 同时附加 QEMU rng-builtin 和现代 virtio-rng。驱动共用 virtio PCI 层，
在队列 0 上只提交一个可写的 256 字节缓冲区，按实际完成长度消耗，清零已读内容。
DNS 客户端核对服务器、端口、事务号、问题名、类型和类别，按相关记录的所有者追踪别名。
解压只允许向前文跳转，校验边界和跳转次数。UDP 回应限 512 字节。
独立镜像需要另行提供 virtio-rng。参见 [Virtio 1.2 §5.4](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)、
[DNS 格式](https://www.rfc-editor.org/rfc/rfc1035.html)与[应答匹配](https://www.rfc-editor.org/rfc/rfc5452.html)。

## TCP 双向传输

使用 `.\run.ps1 --net`，在桌面开两个终端。先在第一个执行第一条命令。
看到等待提示后，在第二个执行第二条命令，把地址替换为 `net info` 显示的本机地址。

```sh
echo response | net serve 8033 | upper > /data/request.txt
```

```sh
echo my request | net connect 10.0.2.15 8033 > /data/reply.txt
```

`cat /data/request.txt` 应输出 `MY REQUEST`，`cat /data/reply.txt` 应输出 `response`。
客户端把标准输入发完后半关闭，再将响应写到标准输出。服务端先读完请求，再发送标准输入，
一次处理一个连接。适合文件或管道。接受、连接、单次网络读写时限各 30 秒。数据为明文。

`netd` 实现主动与被动握手、MSS 协商、累计确认、窗口更新、零窗口探测、
乱序保留和重叠裁剪。使用往返时间和偏差估算超时，重传后忽略歧义样本并退避。
拥塞窗口采用慢启动、拥塞避免和保守的丢包恢复，部分确认时先补齐缺口。
主动关闭保留四元组 240 秒，128 项隔离表用完时继续占用连接槽。重复 FIN 触发再次确认。
不协商窗口缩放、时间戳或 SACK。未验证实机、长时间拥塞、公网互通或完整 RFC 一致性。

[RFC 9293](https://www.rfc-editor.org/rfc/rfc9293.html) · [RFC 6298](https://www.rfc-editor.org/rfc/rfc6298.html) · [RFC 5681](https://www.rfc-editor.org/rfc/rfc5681.html) · [RFC 7766](https://www.rfc-editor.org/rfc/rfc7766.html)

## 回归判据

`smoke --net` 使用 restrict=on，检查服务启动、实际 DHCP 获租和驱动模式。
串口测试还执行 `net info | upper`，临时转发主机 127.0.0.1 的一个随机端口到
来宾 8033，宿主 TCP 客户端实测普通命令的收发、半关闭与落盘。无网卡串口测试验证离线提示。
`smoke --network` 以仅监听 127.0.0.1 临时端口的独立 Python 对端接收 QEMU 以太网帧。
不接入外部网络。测试程序、关闭服务的测试请求仅在这个专项构建中存在。

1. 对端丢弃首次发现包，检查重试、事务号、选项与地址，注入错误事务号和短选项。
   先应答续租再停止应答，检查广播重绑定、过期唤醒、重新获租、端口复用和旧句柄失效。
2. 对端在 ARP 解析前发起回显，核对双向 ARP、跨网段回显及不可达超时。
   逐字节核对 72 轮 UDP、空报文、奇数长度和满载，核对错校验、短缓冲重试、满队列行为。
3. 客户端检查服务冒用、越权帧访问、端点归属、容量与故障退出清理，启动真实 `net` 子进程。
   验证 MSI-X 投递、服务退出撤销登记、驱动释放和进程及文件 slab 清空。
4. 每 5 毫秒限制随机源提供 97 字节，验证短读、补充、边界与复制失败。Shell 专项
   验证缺少设备。对端提供十一个 .test 名称，检查重试、名称压缩、乱序和跨响应别名、
   源地址与端口、错误事务号、错误问题、截断、空响应和循环指针。测试不依赖公网 DNS。
5. 检查 DNS 截断后 TCP 回退、分段长度前缀和超长拒绝。本机两个进程双向各传
   24891 字节。外部对端验证 12033 字节发送、2933 字节乱序接收、序号回绕、重叠、
   复位、拒绝连接、零窗口、重传、重复 FIN、被动接收与最终关闭。独立解析 FAT32
   核对真实 Shell 管道输出、簇链和两份 FAT。

[Virtio 1.2 §5.1](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html) · [Intel 8254x](https://www.intel.com/content/dam/doc/manual/pci-pci-x-family-gbe-controllers-software-dev-manual.pdf) · [QEMU](https://www.qemu.org/docs/master/system/invocation.html) · [ARP](https://www.rfc-editor.org/rfc/rfc826.html) · [IPv4](https://www.rfc-editor.org/rfc/rfc791.html) · [ICMP](https://www.rfc-editor.org/rfc/rfc792.html) · [UDP](https://www.rfc-editor.org/rfc/rfc768.html) · [DHCP](https://www.rfc-editor.org/rfc/rfc2131.html) · [DHCP options](https://www.rfc-editor.org/rfc/rfc2132.html)
