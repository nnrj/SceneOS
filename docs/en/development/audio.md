# HDA playback and checks

Use your own PCM WAV. Start the VM on the host, then run either playback
command in the SceneOS terminal.

```powershell
.\run.ps1 --audio --wav .\sample.wav
```

```sh
play /share/input.wav
cat /share/input.wav | play -
```

On `run` and `image`, `--wav` requires `--audio`. It copies up to 16 MiB
into the read-only boot archive, which remains part of the image. The default
backend for `run` is dsound on Windows and sdl elsewhere. Select a backend
your QEMU supports, for example `--audio alsa`. Add `--console` for COM1.
Files on the data disk work without `--wav`. Ordinary boots leave audio off.

`play` reads the first data chunk after fmt. It accepts 8000–96000 Hz,
little-endian signed 16-bit integer PCM with one or two channels. It skips
ancillary chunks and odd-length padding in a stream, checking bounds, byte
rate and frame alignment. It linearly interpolates to 48 kHz and duplicates
mono into both channels. Compressed formats, high-quality antialiasing,
recording, hardware volume and complex routing are outside this version.

## Regression

```powershell
python tools/scenectl.py smoke --audio --cpus 4 --virtio-disk --lapic-scheduler
python tools/scenectl.py smoke --preset release --audio --pic --pci-ports --tsc-clock
```

The test uses only `build/<preset>/audio-test.wav` for output. Read it after
QMP shutdown. Some QEMU builds leave both length fields zero. Finalize these
only for the exact 44-byte empty header followed by frame-aligned data.
Verify 48 kHz stereo, clipping, half gain, mono doubling, 44.1 kHz pipe
conversion and ordering. QEMU codecs may drop entire blocks under host load.
Keep the serial log and capture when investigating failures.

The kernel verifies stop, DMA release and rebinding. Processes exercise bad
pointers, capacity, normal and fault exits, simultaneous producers, backpressure,
a partial drain, malformed chunks, short input and idle restart. Require MSI
completions, none on PIC, and release of process and file slabs and audio queues.
Regular programs use the same [audio API](../api/audio.md).

## References

[Intel HDA 1.0a](https://www.intel.com/content/dam/www/public/us/en/documents/product-specifications/high-definition-audio-specification.pdf) ·
[PCI MSI](https://github.com/torvalds/linux/blob/master/include/uapi/linux/pci_regs.h) ·
[QEMU controller](https://github.com/qemu/qemu/blob/master/hw/audio/intel-hda.c) ·
[QEMU codec](https://github.com/qemu/qemu/blob/master/hw/audio/hda-codec.c) ·
[WAVEFORMATEX](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatex) ·
[QEMU WAV](https://github.com/qemu/qemu/blob/master/audio/wavaudio.c)
