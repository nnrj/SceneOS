"""Drive the ordinary 1024x768 boot through QEMU's PS/2 devices and read back VGA."""

from __future__ import annotations

from pathlib import Path
import subprocess
import time

if __package__:
    from .qemu_monitor import Monitor
else:
    from qemu_monitor import Monitor


# Sample the centres of character cells, including the background between strokes.
GLYPHS = {
    "0": (14, 17, 19, 21, 25, 17, 14),
    "1": (4, 12, 4, 4, 4, 4, 14),
    ".": (0, 0, 0, 0, 0, 0, 4),
    "é": (2, 4, 14, 17, 31, 16, 14),
    "€": (7, 8, 30, 8, 30, 8, 7),
    "z": (0, 0, 31, 2, 4, 8, 31),
    "y": (0, 0, 17, 17, 15, 1, 14),
    "ü": (10, 0, 17, 17, 17, 17, 15),
    "P": (30, 17, 17, 30, 16, 16, 16),
    "U": (17, 17, 17, 17, 17, 17, 14),
    "S": (15, 16, 16, 14, 1, 1, 30),
    "I": (14, 4, 4, 4, 4, 4, 14),
    "N": (17, 25, 25, 21, 19, 19, 17),
    "T": (31, 4, 4, 4, 4, 4, 4),
    "D": (30, 17, 17, 17, 17, 17, 30),
    "H": (17, 17, 17, 31, 17, 17, 17),
    "E": (31, 16, 16, 30, 16, 16, 31),
    "L": (16, 16, 16, 16, 16, 16, 31),
    "O": (14, 17, 17, 17, 17, 17, 14),
    "$": (4, 15, 20, 14, 5, 30, 4),
}
TERM = 0x102536
PAPER = 0xF8F3E9
FAILURES = ("Desktop unavailable", "Desktop process failed", "Desktop client abnormal exit",
            "Desktop font load failed", "Desktop pinyin data failed")


def pixel(frame: bytes, x: int, y: int) -> int:
    offset = (y * 1024 + x) * 3
    return int.from_bytes(frame[offset:offset + 3], "big")


def text_at(frame, x, y, text, scale, ink, paper):
    for char in text:
        for row, bits in enumerate(GLYPHS[char]):
            for col in range(5):
                expected = ink if bits & (16 >> col) else paper
                if pixel(frame, x + col * scale + scale // 2,
                         y + row * scale + scale // 2) != expected:
                    return False
        x += 6 * scale
    return True


def prompt(frame, row):
    y = 161 + 20 * row
    return (text_at(frame, 88, y, "$", 2, 0xE3EDF0, TERM)
            and pixel(frame, 112, y + 15) == 0x79E1C2)


def digit(frame, value, dx=0, dy=0):
    return text_at(frame, 828 + dx, 347 + dy, value, 6, 0x162F45, PAPER)


def pointer(frame, x, y):
    return pixel(frame, x, y) == 0x091520 and pixel(frame, x + 1, y + 2) == 0xFFFFFF


def verify(command: list[str], serial: Path, timeout: int) -> None:
    directory = serial.parent
    dump = directory / "desktop-check.ppm"
    preview = directory / "desktop-clicked.png"
    preview.unlink(missing_ok=True)
    composition = directory / "desktop-pinyin.png"
    composition.unlink(missing_ok=True)
    plane = (Path(__file__).resolve().parents[1] / "third_party/text/plane.bin").read_bytes()

    def han_at(frame, x, y, text, ink, paper=TERM):
        # At scale 2 each wide cell pair contains a centred 16x16 bitmap.
        for char in text:
            offset = ord(char) * 32
            for row in range(16):
                bits = int.from_bytes(plane[offset:offset + 2], "big")
                for col in range(16):
                    expected = ink if bits & (0x8000 >> col) else paper
                    if pixel(frame, x + 4 + col, y + row) != expected:
                        return False
                offset += 2
            x += 24
        return True

    def first_item(frame, char):
        return han_at(frame, 280, 669, char, 0xF2F9FA, 0x276255)

    def candidate(char):
        expect(f"pinyin candidate U+{ord(char):04X}", lambda f: first_item(f, char))
    deadline = time.monotonic() + timeout
    process = subprocess.Popen(command, cwd=directory, stdin=subprocess.PIPE,
                               stdout=subprocess.PIPE, text=True)

    def check(stage):
        log = serial.read_text(encoding="utf-8", errors="replace") if serial.exists() else ""
        for marker in ("[PANIC]", "[EXCEPTION]", *FAILURES):
            if marker in log:
                raise ValueError(f"desktop failed during {stage}: {marker}")
        if time.monotonic() >= deadline or process.poll() is not None:
            raise ValueError(f"desktop did not reach {stage}, see {serial} and {dump}")
        return log

    def send(line, delay=0.08):
        check(line)
        monitor.hmp(line)
        time.sleep(delay)

    def expect(stage, predicate, marker=None):
        # PPM works even in QEMU builds without libpng. Wait for a complete,
        # fresh frame, then retry while the guest is still painting.
        while True:
            log = check(stage)
            if marker and marker not in log.splitlines():
                time.sleep(0.05)
                continue
            dump.unlink(missing_ok=True)
            send(f"screendump {dump.name}", 0.04)
            while True:
                check(stage)
                if dump.is_file():
                    parts = dump.read_bytes().split(b"\n", 3)
                    if len(parts) == 4:
                        if parts[:3] != [b"P6", b"1024 768", b"255"]:
                            raise ValueError(f"unexpected QEMU screen mode: {parts[:3]}")
                        if len(parts[3]) == 1024 * 768 * 3:
                            break
                time.sleep(0.03)
            if predicate(parts[3]):
                print(f"Desktop verified: {stage} ({timeout + time.monotonic() - deadline:.1f}s)", flush=True)
                return
            time.sleep(0.08)

    def keys(sequence):
        for key in sequence.split():
            send(f"sendkey {key} 30", 0.09)

    def layout(name):
        expect(f"keyboard layout {name}", lambda f: text_at(
            f, 922, 732, name, 2, 0xEAF3F3, 0x183448))

    x, y = 512, 384

    def move(tx, ty):
        nonlocal x, y
        while (x, y) != (tx, ty):
            dx = max(-85, min(85, tx - x))
            dy = max(-85, min(85, ty - y))
            send(f"mouse_move {dx} {dy}")
            x += dx
            y += dy
        expect(f"pointer at {x},{y}", lambda f: pointer(f, x, y))

    def click():
        send("mouse_button 1")
        send("mouse_button 0")

    try:
        monitor = Monitor(process, deadline)
        expect("shell prompt, pointer and zero", lambda f: prompt(f, 3)
               and pointer(f, x, y) and digit(f, "0"), "Desktop ready")
        keys("e c h o spc h e l l o x backspace spc shift-backslash spc u p p e r ret")
        expect("pipeline printed HELLO", lambda f: prompt(f, 5)
               and text_at(f, 64, 241, "HELLO", 2, 0xE3EDF0, TERM))
        keys("e c h o spc h e l l o spc shift-dot spc slash d a t a slash t dot t x t ret")
        expect("redirected output", lambda f: prompt(f, 6))
        keys("c a t spc slash d a t a slash t dot t x t spc shift-backslash spc u p p e r ret")
        expect("read back FAT32 via cat", lambda f: prompt(f, 8)
               and text_at(f, 64, 301, "HELLO", 2, 0xE3EDF0, TERM))
        keys("m k d i r spc slash d a t a slash d ret")
        expect("created folder", lambda f: prompt(f, 9))
        keys("e c h o spc 1 spc shift-dot spc slash d a t a slash d slash a ret")
        expect("redirected into folder", lambda f: prompt(f, 10))
        keys("m v spc slash d a t a slash d slash a spc slash d a t a slash a ret")
        expect("moved to parent directory", lambda f: prompt(f, 11))
        keys("c p spc slash d a t a slash a spc slash d a t a slash d slash t ret")
        expect("copied into folder", lambda f: prompt(f, 12))
        keys("c a t spc slash d a t a slash d slash t ret")
        expect("nested file readback", lambda f: prompt(f, 14)
               and text_at(f, 64, 421, "1", 2, 0xE3EDF0, TERM))
        keys("r m spc slash d a t a slash d slash t ret")
        expect("removed nested file", lambda f: prompt(f, 15))
        keys("r m d i r spc slash d a t a slash d ret")
        expect("removed empty folder", lambda f: prompt(f, 16))
        move(898, 442)
        expect("old cursor area restored", lambda f: pixel(f, 513, 386) == TERM)
        click()
        expect("click incremented counter", lambda f: digit(f, "1") and pointer(f, x, y))
        # Optional human-readable copy. Assertions only use the raw PPM.
        try:
            send(f"screendump {preview.name} -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        monitor.wheel("down")
        expect("vertical wheel down", lambda f: digit(f, "0"))
        monitor.wheel("up")
        expect("vertical wheel up", lambda f: digit(f, "1"))
        if "PS/2 mouse protocol: Explorer" in check("mouse protocol"):
            monitor.button("side", True)
            expect("side button decrement", lambda f: digit(f, "0"))
            monitor.wheel("right")
            expect("horizontal right while side held", lambda f: digit(f, "1"))
            monitor.wheel("left")
            expect("horizontal left while side held", lambda f: digit(f, "0"))
            monitor.button("side", False)
            monitor.button("extra", True)
            monitor.button("extra", False)
            expect("extra button increment", lambda f: digit(f, "1"))
        move(780, 442)
        click()
        expect("reset restored zero", lambda f: digit(f, "0"))
        move(824, 275)
        send("mouse_button 1")
        move(774, 325)
        send("mouse_button 0")
        expect("title bar drag", lambda f: digit(f, "0", -50, 50))
        move(867, 325)
        click()
        expect("counter minimized", lambda f: pixel(f, 750, 400) != PAPER)
        move(392, 739)
        click()
        expect("counter restored", lambda f: digit(f, "0", -50, 50))
        move(906, 325)
        click()
        expect("counter closed", lambda f: pixel(f, 750, 400) != PAPER,
               "Desktop reaped counter")
        move(392, 739)
        click()
        expect("counter relaunched", lambda f: digit(f, "0", -50, 50))
        keys("tab e x i t ret")
        expect("terminal closed", lambda f: pixel(f, 100, 180) != TERM,
               "Desktop reaped terminal")
        move(234, 739)
        click()
        expect("new shell prompt", lambda f: prompt(f, 3) and not prompt(f, 5))
        keys("c o u n t e r ret")
        expect("shell survived direct GUI command", lambda f: prompt(f, 5))
        layout("US")
        keys("f8")
        layout("INTL")
        keys("e c h o spc apostrophe e alt_r-e left backspace right")
        expect("scalar editing retained one accented letter", lambda f:
               text_at(f, 172, 261, "é", 2, 0x79E1C2, TERM)
               and pixel(f, 184, 276) == 0x79E1C2)
        keys("apostrophe e left delete ret")
        expect("UTF-8 echo through pipes", lambda f: prompt(f, 7)
               and text_at(f, 64, 281, "é", 2, 0xE3EDF0, TERM))
        keys("f8")
        layout("DE")
        keys("e c h o spc y z bracket_left alt_r-e ret")
        expect("German QWERTZ, umlaut and AltGr", lambda f: prompt(f, 9)
               and text_at(f, 64, 321, "zyü€", 2, 0xE3EDF0, TERM))
        move(937, 736)
        click()
        move(760, 616)
        layout("US")
        keys("e c h o spc f9")
        layout("PIN")
        keys("n i h a o")
        candidate("你")
        keys("equal")
        candidate("伱")
        keys("minus spc")
        candidate("好")
        keys("backspace")
        candidate("你")
        keys("1")
        candidate("好")
        move(308, 677)
        click()
        expect("mouse selection inserted both characters", lambda f:
               han_at(f, 172, 341, "你好", 0x79E1C2) and pixel(f, 220, 356) == 0x79E1C2)
        keys("left backspace end")
        expect("wide character editing", lambda f:
               han_at(f, 172, 341, "好", 0x79E1C2) and pixel(f, 196, 356) == 0x79E1C2)
        keys("left n i spc ret")
        expect("UTF-8 Chinese through shell pipes", lambda f:
               prompt(f, 11) and han_at(f, 64, 361, "你好", 0xE3EDF0))
        move(760, 616)
        keys("x i apostrophe a n")
        candidate("西")
        keys("spc")
        candidate("安")
        try:
            send(f"screendump {composition.name} -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("esc")
        expect("cancel pending selection", lambda f: prompt(f, 11) and not first_item(f, "安"))
        keys("n i")
        candidate("你")
        keys("tab tab h a o")
        candidate("好")
        keys("esc ctrl-spc")
        layout("US")
        move(816, 736)
        click()
        layout("PIN")
        keys("f9")
        layout("US")
        keys("num_lock e c h o spc kp_1 kp_0 kp_enter")
        expect("keypad digits and Enter", lambda f: prompt(f, 13)
               and text_at(f, 64, 401, "10", 2, 0xE3EDF0, TERM))
        keys("num_lock e c h o spc 0 kp_4 1 kp_enter")
        expect("keypad navigation with Num Lock off", lambda f: prompt(f, 15)
               and text_at(f, 64, 441, "10", 2, 0xE3EDF0, TERM))
        keys("c a l c spc 1 1 slash 1 0 ret")
        expect("floating point result after scroll", lambda f: prompt(f, 16)
               and text_at(f, 64, 461, "1.1", 2, 0xE3EDF0, TERM))
        keys("e c h o spc 1 0 spc shift-dot spc slash d a t a slash f9 n i h a o spc spc f9")
        expect("Chinese file path in redirect", lambda f:
               han_at(f, 304, 481, "你好", 0x79E1C2))
        keys("ret")
        expect("Chinese file saved", lambda f: prompt(f, 16)
               and han_at(f, 304, 461, "你好", 0xE3EDF0))
        keys("c a t spc slash d a t a slash f9 n i h a o spc spc f9 ret")
        expect("Chinese FAT32 file readback", lambda f: prompt(f, 16)
               and han_at(f, 232, 441, "你好", 0xE3EDF0)
               and text_at(f, 64, 461, "10", 2, 0xE3EDF0, TERM))
    finally:
        if process.poll() is None:
            process.kill()
        process.wait()
        process.stdin.close()
