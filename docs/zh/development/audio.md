# HDA 输出与播放验收

准备一个自己的 PCM WAV 文件。先在主机启动虚拟机，再在 SceneOS 终端执行任一播放命令。

```powershell
.\run.ps1 --audio --wav .\sample.wav
```

```sh
play /share/input.wav
cat /share/input.wav | play -
```

`run` 和 `image` 的 `--wav` 要求 `--audio`，把最多 16 MiB 的 WAV 复制到只读启动归档，
会随生成的镜像一起保存。`run` 默认在 Windows 用 dsound，在其他平台用 sdl。
可显式选择 QEMU 支持的后端，例如 `--audio alsa`。串口可加 `--console`。
不加 `--wav` 也能直接播放数据盘中的文件。普通启动不开声音。

`play` 读第一个 data 块，要求先出现 fmt 块，支持 8000 至 96000 Hz、16 位小端
整数 PCM、单声道或双声道。逐块跳过附加数据及奇数字节填充，校验块边界、
字节率和帧对齐。流式线性插值到 48 kHz，单声道复制到左右两路。
目前没有压缩解码、高质量抗混叠滤波、采集、硬件音量或复杂路由。

## 回归

```powershell
python tools/scenectl.py smoke --audio --cpus 4 --virtio-disk --lapic-scheduler
python tools/scenectl.py smoke --preset release --audio --pic --pci-ports --tsc-clock
```

测试仅写入 `build/<preset>/audio-test.wav`。由 QMP 退出后读取，个别 QEMU 构建
留下两个零长度字段，仅对精确匹配的 44 字节空头且实际数据按帧对齐时补写长度。
验证 48 kHz 双声道、限幅、半音量、单声道倍采样、44.1 kHz 管道转换及顺序。
QEMU 编解码器在主机过载时可能整块丢帧，失败时保留串口日志和文件排查。

内核先验证停机、DMA 释放与重新绑定。进程覆盖无效指针、容量、退出、
异常、两个生产者、背压、短写排空、损坏块、截断输入、空闲重启。
要求 MSI 有完成中断且 PIC 为零，进程和文件 slab、音频队列回收。
普通程序使用同一个[音频接口](../api/audio.md)。

## 参考

[Intel HDA 1.0a](https://www.intel.com/content/dam/www/public/us/en/documents/product-specifications/high-definition-audio-specification.pdf) ·
[PCI MSI](https://github.com/torvalds/linux/blob/master/include/uapi/linux/pci_regs.h) ·
[QEMU controller](https://github.com/qemu/qemu/blob/master/hw/audio/intel-hda.c) ·
[QEMU codec](https://github.com/qemu/qemu/blob/master/hw/audio/hda-codec.c) ·
[WAVEFORMATEX](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatex) ·
[QEMU WAV](https://github.com/qemu/qemu/blob/master/audio/wavaudio.c)
