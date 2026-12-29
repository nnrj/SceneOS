# PCM audio output

Add the standalone Limine token `audio=hda` to enable playback on graphical
or serial boots. The driver claims the first PCI 04:03:00 endpoint and uses one
direct analog route and one output stream. QEMU intel-hda with hda-output is
the tested configuration. The desktop and shell can still start with audio
disabled, missing or unavailable. Recording stays disabled. See
[playback and checks](../development/audio.md).

## Process interface

The functions below are in `<scene.h>`. Call 45 takes operation, value, frame
count and three zeros. Set all unused arguments to zero. One stream per process,
eight total. Children open their own streams.

| Operation | User call | Semantics |
| --- | --- | --- |
| 0 | `audio_open()` | Allocate an empty 8192-frame queue with volume 100 |
| 1 | `audio_write(stereo, frames)` | Value is a pointer. Wait for room for 1–1024 frames, copy the batch and return its frame count |
| 2 | `audio_volume(percent)` | Set an integer gain from 0 to 100 for samples awaiting mixing |
| 3 | `audio_drain()` | Wait until the link position covers this stream's last frame. The host can still buffer samples |
| 4 | `audio_close()` | Discard unmixed frames and release the queue. Submitted DMA audio can still play |

Each frame holds a little-endian `int16_t` left sample followed by a right sample
at 48000 Hz. Success returns zero except for writes. Errors return negative
codes and set thread-local errno. ENODEV (19) means output unavailable, EBUSY
duplicate open or all slots occupied, EBADF no stream, EINVAL invalid arguments,
EFAULT unreadable input and ENOMEM failed allocation. Wait cancellation returns
ECANCELED and device loss while waiting returns EIO. Both normal and abnormal
exit release the queue. Drain before closing for complete playback.

## Kernel constraints

Calls use the BSP service. Copy user samples to a private buffer before waiting.
Short preemption exclusions protect publication and mixing. A high-priority
worker scales individual streams, accumulates 1024 frames in 32-bit integers and
saturates the result to 16 bits. A new stream joins the next mix after collecting
3072 frames, a drain request or 35 ms. The 16-period DMA ring starts with two
silent periods and targets five periods from the current period's start.
Stop after about half a second of silence. Clear the ring and reset the position
when new samples arrive.

The [PCI layer](pci.md) owns coherent DMA and a dedicated MSI vector. The interrupt
only acknowledges status, records errors and wakes the worker. The worker checks
LPIB with a timeout and uses polling when MSI is unavailable. Ambiguous wrap,
missed write margins, stalls or transfer errors disable output and wake waiters.
Detach the interrupt and release DMA only after confirmed stop, reset and bus
master disable. Retain resources on uncertain shutdown.
