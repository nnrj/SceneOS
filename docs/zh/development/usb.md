# USB 输入和拔插验收

从仓库根目录运行 `.\run.ps1 --usb`，在 QEMU 窗口内移动主机指针并按屏幕位置点击。
`.\run.ps1 --usb mouse` 改用相对鼠标。两种方式均关闭 i8042，接入
[QEMU xHCI](https://www.qemu.org/docs/master/system/devices/usb.html)、键盘和所选指针。
只使用模拟设备，不直通宿主 USB。镜像构建的 `--usb` 只写入启动参数。
默认启动保留 PS/2。详见[接口和限制](../api/usb.md)。

```powershell
python tools/scenectl.py smoke --pci --cpus 4 --lapic-scheduler --timeout 35
python tools/scenectl.py smoke --preset release --pci --pci-ports --pic --tsc-clock --timeout 35
python tools/scenectl.py smoke --desktop --usb --cpus 4 --virtio-disk --lapic-scheduler --timeout 90
python tools/scenectl.py smoke --preset release --desktop --usb mouse --pic --tsc-clock --timeout 90
python tools/scenectl.py smoke --settings --usb
python tools/scenectl.py smoke --programs --usb
```

- PCI 专项在桥后挂全速键盘。两轮启动、每轮 33 次地址分配和释放、70 次设备描述符读取，
  覆盖命令、控制传输和事件环回绕。请求不存在的描述符应返回 STALL，释放槽后重新寻址。
  关闭时检查 DMA、页表、堆和 MSI-X。另查非整字节轴、描述符截断、六键溢出和重复。
- 桌面专项检查锁定灯、按住连发、连发与拖动中拔出、原端口重接，随后执行原有
  Shell、窗口、点击、滚轮、布局和拼音像素回归。外设均须重新枚举，MSI-X 计数在 APIC
  下大于零，在 PIC 下为零。串口不应报告 PS/2 启动。
- 设置专项在 125% 缩放且相对速度减半时检查坐标板位置并点击保存，重启后验证偏好。
  程序专项检查绝对位置边界、旧接口增量、写回失败重试和未知选项拒绝。
- 以上记录只覆盖 QEMU。低速实物设备、固件交接差异和失联控制器仍需独立验证。
