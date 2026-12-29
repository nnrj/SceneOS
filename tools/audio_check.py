"""Exercise the complete guest mixer and HDA DMA path using a file-only sink."""

from pathlib import Path
import re
import struct
import subprocess
import time
import wave

if __package__:
    from .qemu_monitor import Monitor
else:
    from qemu_monitor import Monitor


def fixture(rate: int, channels: int, data: bytes) -> bytes:
    fmt = struct.pack("<HHIIHH", 1, channels, rate, rate * channels * 2, channels * 2, 16)
    chunks = (b"WAVEJUNK" + struct.pack("<I", 3) + b"pad\0fmt " + struct.pack("<I", len(fmt))
              + fmt + b"data" + struct.pack("<I", len(data)) + data)
    return b"RIFF" + struct.pack("<I", len(chunks)) + chunks


def fixtures() -> dict[str, bytes]:
    mono = fixture(24000, 1, struct.pack("<h", 13579) * 3073)
    stereo = fixture(44100, 2, struct.pack("<hh", -8000, 16000) * 4410)
    return {"share/mono.wav": mono, "share/stereo.wav": stereo,
            "share/bad.wav": mono[:16] + b"\xff" * 4 + mono[20:],
            "share/short.wav": mono[:65]}


def check_capture(path: Path, log: bytes, pic: bool) -> None:
    for key, minimum in ((b"Audio periods with concurrent producers", 20),
                         (b"HDA completion interrupts", 0 if pic else 30)):
        result = re.search(key + rb": (\d+)", log)
        if not result or int(result[1]) < minimum or (minimum == 0 and int(result[1])):
            raise ValueError(f"unexpected or missing {key.decode()}")
    # Some QEMU builds leave both lengths at zero even after a successful
    # QMP quit. Only finalize their exact fixed-format, frame-aligned sink.
    raw = path.read_bytes()
    if raw[:44] == empty_sink_header() and len(raw) > 44 and len(raw) % 4 == 0:
        with path.open("r+b") as file:
            file.seek(4)
            file.write(struct.pack("<I", len(raw) - 8))
            file.seek(40)
            file.write(struct.pack("<I", len(raw) - 44))
    try:
        with wave.open(str(path), "rb") as capture:
            if (capture.getframerate(), capture.getsampwidth(), capture.getnchannels()) != (48000, 2, 2):
                raise ValueError("unexpected HDA capture format")
            data = capture.readframes(capture.getnframes())
            if len(data) != capture.getnframes() * 4 or len(raw) != len(data) + 44:
                raise ValueError("inconsistent HDA capture lengths")
    except (EOFError, wave.Error) as exc:
        raise ValueError(f"invalid HDA capture {path}") from exc
    frames = list(struct.iter_unpack("<hh", data))
    previous = -1
    for name, left, right, low, high in (
        ("saturation", 32767, -32768, 24000, 50507),
        ("gain", 6000, -2000, 740, 753),
        ("mono 24 kHz", 13579, 13579, 6120, 6146),
        ("stereo 44.1 kHz", -8000, 16000, 4780, 4800),
    ):
        matches = [i for i, (l, r) in enumerate(frames)
                   if abs(l - left) <= 2 and abs(r - right) <= 2]
        if not low <= len(matches) <= high or matches[0] <= previous:
            raise ValueError(f"HDA {name} mismatch: {len(matches)} of {len(frames)} frames")
        print(f"HDA {name}: {len(matches)} captured frames")
        previous = matches[-1]


def empty_sink_header() -> bytes:
    return struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 0, b"WAVEfmt ", 16, 1, 2,
                       48000, 192000, 4, 16, b"data", 0)


def verify(command, serial: Path, timeout: int, capture: Path, pic: bool) -> None:
    capture.unlink(missing_ok=True)
    deadline = time.monotonic() + timeout
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                          cwd=Path(__file__).resolve().parent.parent) as process:
        try:
            monitor = Monitor(process, deadline)
            while process.poll() is None and time.monotonic() < deadline:
                log = serial.read_bytes() if serial.is_file() else b""
                if b"[PANIC]" in log or b"[EXCEPTION]" in log:
                    raise ValueError("guest audio failure")
                if b"Init process reaped" in log and b"BSP idle interrupt wakeup: verified" in log:
                    time.sleep(0.65)
                    monitor.quit()
                    if process.wait(timeout=5):
                        raise ValueError("QEMU failed to finalize audio capture")
                    final = serial.read_bytes()
                    if b"HDA playback stopped" in final:
                        raise ValueError("HDA stopped before idle")
                    check_capture(capture, final, pic)
                    return
                time.sleep(0.1)
            raise ValueError("audio smoke stopped before init finished")
        except subprocess.TimeoutExpired as exc:
            raise ValueError("QEMU audio shutdown timed out") from exc
        finally:
            if process.poll() is None:
                process.kill()
