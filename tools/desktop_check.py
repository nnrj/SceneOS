"""Drive the desktop through PS/2 or USB and read back the scanout."""

from __future__ import annotations

import os
from pathlib import Path
from queue import Empty
import subprocess
import time

if __package__:
    from . import gpu_check, outline_check, virgl_display
    from .qemu_monitor import Monitor
else:
    import gpu_check, outline_check, virgl_display
    from qemu_monitor import Monitor


TERM = 0x102536
PAPER = 0xF8F3E9
FAILURES = ("Desktop unavailable", "Desktop process failed", "Desktop client abnormal exit",
            "Desktop font load failed", "Desktop using bitmap fallback", "Desktop pinyin data failed",
            "virtio-gpu: initialization failed", "virtio-gpu: presentation failed")


def pixel(frame: bytes, x: int, y: int, stride=1024) -> int:
    offset = (y * stride + x) * 3
    return int.from_bytes(frame[offset:offset + 3], "big")


def text_at(frame, x, y, text, scale, ink, paper, *, cells=1, skip=0, stride=1024, dpi=100):
    width = cells * 6 * scale * dpi // 100
    for char in text:
        rows = outline_check.scanlines(char, width, 8 * scale * dpi // 100, ink, paper)
        for row, expected in enumerate(rows):
            start = ((y + row) * stride + x) * 3
            if frame[start + 3 * skip:start + len(expected)] != expected[3 * skip:]:
                return False
        x += width
        skip = 0
    return True


def sized_text_at(frame, x, y, text, height, ink, paper, *, stride=1024, dpi=100):
    advance = height * 3 // 4
    for char in text:
        w, h = pos(x + advance, dpi) - pos(x, dpi), pos(y + height, dpi) - pos(y, dpi)
        for row, expected in enumerate(outline_check.scanlines(char, w, h, ink, paper)):
            start = ((pos(y, dpi) + row) * stride + pos(x, dpi)) * 3
            if frame[start:start + len(expected)] != expected:
                return False
        x += advance
    return True


def prompt(frame, row):
    y = 161 + 20 * row
    return (text_at(frame, 88, y, "$", 2, 0xE3EDF0, TERM)
            and pixel(frame, 112, y + 16) == 0x79E1C2)


def digit(frame, value, dx=0, dy=0):
    return text_at(frame, 828 + dx, 347 + dy, value, 6, 0x162F45, PAPER)


def pos(n, dpi):
    return (n * dpi + 99) // 100


def pointer(frame, x, y, stride=1024, dpi=100):
    return (pixel(frame, x, y, stride) == 0x091520 and
            pixel(frame, x + pos(1, dpi), y + pos(2, dpi), stride) == 0xFFFFFF)


def check_local_display(monitor, check):
    """Exercise the Windows launcher's actual connection before QMP input."""
    with virgl_display.connection(monitor) as display:
        frame = bytearray(1024 * 768 * 3)

        def wait(predicate):
            while not predicate(frame):
                check("local display channel")
                try:
                    item = display.next_frame(0.2)
                except Empty:
                    continue
                if len(item) == 2:
                    if item != (1024, 768):
                        raise ValueError(f"unexpected local display size {item}")
                    continue
                x, y, ppm = item
                _, size, _, rgb = ppm.split(b"\n", 3)
                w, h = map(int, size.split())
                for i in range(h):
                    offset = ((y + i) * 1024 + x) * 3
                    frame[offset:offset + w * 3] = rgb[3 * i * w:3 * (i + 1) * w]

        wait(lambda f: prompt(f, 3) and digit(f, "0") and pointer(f, 512, 384))
        display.key(65, ord("a"), True)
        time.sleep(0.04)
        display.release()
        display.pointer(532, 384, 0)
        wait(lambda f: text_at(f, 112, 221, "a", 2, 0x79E1C2, TERM) and pointer(f, 532, 384))
        display.key(27, 0xff1b, True)
        time.sleep(0.04)
        display.release()
        display.pointer(512, 384, 0)
        wait(lambda f: prompt(f, 3) and pointer(f, 512, 384) and not pointer(f, 532, 384))
    print("Desktop verified: private Windows display, keyboard and pointer", flush=True)


def verify(command: list[str], serial: Path, timeout: int, *, windows: bool = False,
           programs: bool = False, resize: bool = False, shortcuts: bool = False,
           launcher: bool = False, mode: tuple[int, int] | None = None,
           file_manager: bool = False, clipboard: bool = False, drag_drop: bool = False,
           settings: bool = False, reboot: bool = False, codepoints: bool = False,
           phrases: bool = False, bidi: bool = False, usb: str | None = None,
           automation: bool = False, gpu: bool = False, firmware: bool = False,
           reset_gpu: bool = False, virgl: bool = False, lose_renderer: bool = False) -> None:
    width, height = mode or (1024, 768)
    directory = serial.parent
    dump = directory / "desktop-check.ppm"
    preview = directory / "desktop-clicked.png"
    composition = directory / "desktop-pinyin.png"
    if launcher:
        for part in ("start", "search", "taskbar", "task-menu", "start-150"):
            (directory / f"desktop-{part}.png").unlink(missing_ok=True)
    elif shortcuts and not reboot:
        for part in ("icons", "icon-menu", "icons-150"):
            (directory / f"desktop-{width}x{height}-{part}.png").unlink(missing_ok=True)
    elif resize:
        for part in ("maximized", "window-menu", "snap"):
            (directory / f"desktop-{width}x{height}-{part}.png").unlink(missing_ok=True)
    elif mode:
        preview = directory / f"desktop-{width}x{height}.png"
        native_preview = directory / f"desktop-{width}x{height}-150.png"
        preview.unlink(missing_ok=True)
        native_preview.unlink(missing_ok=True)
        (directory / f"desktop-{width}x{height}-zoom.png").unlink(missing_ok=True)
    elif automation:
        (directory / "desktop-review.png").unlink(missing_ok=True)
    elif bidi:
        (directory / "desktop-bidi.png").unlink(missing_ok=True)
    elif phrases:
        (directory / "desktop-phrases.png").unlink(missing_ok=True)
    elif codepoints:
        (directory / "desktop-unicode.png").unlink(missing_ok=True)
    elif settings:
        if not reboot:
            (directory / "desktop-settings.png").unlink(missing_ok=True)
            (directory / "desktop-confirm.png").unlink(missing_ok=True)
    elif drag_drop:
        (directory / "desktop-drag.png").unlink(missing_ok=True)
    elif clipboard:
        (directory / "desktop-clipboard.png").unlink(missing_ok=True)
        (directory / "desktop-selection.png").unlink(missing_ok=True)
    elif file_manager:
        (directory / "desktop-files.png").unlink(missing_ok=True)
        (directory / "desktop-navigation.png").unlink(missing_ok=True)
        (directory / "desktop-address.png").unlink(missing_ok=True)
        (directory / "desktop-file-menu.png").unlink(missing_ok=True)
        (directory / "desktop-scroll.png").unlink(missing_ok=True)
    elif windows:
        (directory / "desktop-windows.png").unlink(missing_ok=True)
        (directory / "desktop-alt-tab.png").unlink(missing_ok=True)
        (directory / "desktop-controls.png").unlink(missing_ok=True)
    else:
        preview.unlink(missing_ok=True)
        composition.unlink(missing_ok=True)
    plane = (Path(__file__).resolve().parents[1] / "third_party/text/plane.bin").read_bytes()

    def han_at(frame, x, y, text, ink, paper=TERM):
        for char in text:
            if outline_check.mask(char, 24, 16) is not None:
                if not text_at(frame, x, y, char, 2, ink, paper, cells=2):
                    return False
                x += 24
                continue
            # Unifont remains the fallback for Hangul and visible controls.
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
    endpoint = gpu_check.listen(command) if reset_gpu or lose_renderer else None
    local_display = os.name == "nt" and virgl and not settings and endpoint is not None
    if local_display:
        command.extend(["-vnc", "none"])
    recovery_marker = ("VirGL lost, continuing on firmware framebuffer" if lose_renderer else
                       "virtio-gpu: reset recovered, VirGL region replayed" if virgl else
                       "virtio-gpu: reset recovered, full scanout restored")
    try:
        process = subprocess.Popen(command, cwd=directory, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, text=True,
                                   env=virgl_display.environment() if virgl else None)
    except BaseException:
        if endpoint:
            endpoint.close()
        raise

    def check(stage):
        log = serial.read_text(encoding="utf-8", errors="replace") if serial.exists() else ""
        for marker in ("[PANIC]", "[EXCEPTION]", *FAILURES):
            if marker in log:
                raise ValueError(f"desktop failed during {stage}: {marker}")
        if mode and "SceneOS serial console" in log:
            raise ValueError(f"firmware did not provide {width}x{height}, see {serial}")
        if usb and ("USB input controller failed" in log or "USB unsupported or failed port" in log):
            raise ValueError(f"USB failure during {stage}, see {serial}")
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
                        if parts[:3] != [b"P6", f"{width} {height}".encode("ascii"), b"255"]:
                            raise ValueError(f"unexpected QEMU screen mode: {parts[:3]}")
                        row = width * 3
                        padded = (row + 3) & ~3
                        if len(parts[3]) == row * height:
                            frame = parts[3]
                            break
                        # Some QEMU builds include pixman's row padding in P6
                        # even though the PPM header gives the visible width.
                        if len(parts[3]) == padded * height:
                            frame = b"".join(parts[3][i:i + row] for i in range(0, padded * height, padded))
                            break
                time.sleep(0.03)
            if predicate(frame):
                print(f"Desktop verified: {stage} ({timeout + time.monotonic() - deadline:.1f}s)", flush=True)
                return
            time.sleep(0.08)

    def keys(sequence):
        for key in sequence.split():
            send(f"sendkey {key} 30", 0.09)

    def layout(name):
        expect(f"keyboard layout {name}", lambda f: text_at(
            f, 922, 732, name, 2, 0xEAF3F3, 0x183448))

    x, y = width // 2, height // 2

    def move(tx, ty, dpi=100, *, sizing=False):
        nonlocal x, y
        if usb == "tablet":
            monitor.absolute(tx, ty, width, height)
            x, y = tx, ty
        while (x, y) != (tx, ty):
            dx = max(-85, min(85, tx - x))
            dy = max(-85, min(85, ty - y))
            send(f"mouse_move {dx} {dy}")
            x += dx
            y += dy
        if sizing:
            expect(f"resize cursor at {x},{y}", lambda f:
                   pixel(f, x, y, width) == 0xFFFFFF and pixel(f, x - 8, y - 8, width) == 0xFFFFFF)
        else:
            expect(f"pointer at {x},{y}", lambda f: pointer(f, x, y, width, dpi))

    def click():
        send("mouse_button 1")
        send("mouse_button 0")

    def launcher_checks():
        def capture(part):
            try:
                send(f"screendump desktop-{part}.png -f png")
            except ValueError as error:
                print(f"Optional preview unavailable: {error}")

        def button(name):
            monitor.button(name, True)
            monitor.button(name, False)

        def start(f):
            return text_at(f, 64, 371, "Search apps", 2, 0x466471, 0xEAF4F7)

        def result(f, name, index=0, color=0x295064):
            return text_at(f, 82, 422 + index * 50, name, 2, 0xF0F8FB, color)

        def active(f, index):
            return pixel(f, 238 + index * 158, 756) == 0x7FE5C4

        def thumbnail(f, index, name):
            return text_at(f, 169 + index * 158, 544, name, 2, 0xF2F9FA, 0x1A384E)

        def task_item(f, index, row, name, enabled=True):
            return text_at(f, 180 + index * 158, 541 + 34 * row, name, 2,
                           0x102B40 if enabled else 0x829399, 0xD1E8EF if row == 0 else 0xF3F8F9)

        keys("meta_l-s")
        expect("Win+S focuses app search", lambda f: start(f) and result(f, "Terminal") and
               sized_text_at(f, 122, 732, "F1", 14, 0xABC9D5, 0x295064) and
               sized_text_at(f, 896, 732, "F8", 14, 0xABC9D5, 0x183448))
        capture("start")
        keys("end")
        expect("End selects the final app", lambda f: result(f, "Settings", 4))
        keys("home shift-c a l x ret")
        expect("no match keeps Enter local to Start", lambda f: text_at(
            f, 38, 424, "No matching apps", 2, 0xC8DEE6, 0x102B40))
        keys("left delete c")
        expect("edit filters by name ignoring case", lambda f: result(f, "Calculator") and
               text_at(f, 58, 371, "Calc", 2, 0x143345, 0xEAF4F7))
        capture("search")
        keys("ctrl-a")
        expect("select search text", lambda f: text_at(f, 58, 371, "Calc", 2, 0xFFFFFF, 0x1B6784))
        keys("e x p l")
        expect("alias resolves only the Files app", lambda f: result(f, "Files"))
        move(322, 378)
        send("mouse_button 1")
        move(255, 379)
        send("mouse_button 0")
        expect("release outside Clear keeps the filter", lambda f: result(f, "Files"))
        move(321, 378)
        click()
        move(410, 385)
        expect("Clear restores all applications", lambda f: start(f) and result(f, "Terminal"))
        keys("c m d esc")
        expect("cancel returns to shell without typing", lambda f: prompt(f, 3) and active(f, 0))
        keys("ctrl-esc f i e s")
        move(82, 380)
        click()
        keys("l")
        expect("pointer positions search caret", lambda f: result(f, "Files"))
        move(112, 426)
        click()
        expect("filtered first row launches Files", lambda f: active(f, 2) and
               text_at(f, 246, 161, "Files", 2, 0x152E40, 0xF1F7F4))
        keys("alt-f4")
        expect("search-launched Files closes", lambda f: prompt(f, 3), "Desktop reaped browse")
        keys("meta_l c a l c ret")
        expect("keyboard search runs Calculator", lambda f: active(f, 2) and
               text_at(f, 630, 240, "0", 3, 0x152E40, 0xEDF2F5))
        keys("meta_l-t")
        expect("Win+T previews Terminal without activation", lambda f:
               active(f, 2) and thumbnail(f, 0, "Terminal") and pixel(f, 182, 718) == 0x7FE5C4 and
               pixel(f, 244, 625) == TERM)
        keys("meta_l-t")
        expect("next task shows Counter content", lambda f: thumbnail(f, 1, "Counter") and
               active(f, 2) and pixel(f, 374, 595) == PAPER)
        capture("taskbar")
        keys("meta_l-shift-t")
        expect("reverse task order", lambda f: thumbnail(f, 0, "Terminal") and active(f, 2))
        keys("end right esc")
        expect("Esc cancels task navigation", lambda f: active(f, 2) and not thumbnail(f, 0, "Terminal"))
        keys("meta_l-t right ret")
        expect("Enter activates task", lambda f: active(f, 1))
        keys("meta_l-t end shift-f10")
        expect("keyboard menu targets background Calculator", lambda f:
               active(f, 1) and task_item(f, 2, 0, "Switch to") and task_item(f, 2, 3, "Maximize", False))
        capture("task-menu")
        keys("c")
        expect("task menu closes background client", lambda f: active(f, 1) and digit(f, "0"),
               "Desktop reaped calculator")
        move(213, 736)
        button("right")
        expect("Terminal task menu preserves Counter focus", lambda f:
               active(f, 1) and task_item(f, 0, 3, "Maximize"))
        keys("n")
        expect("minimize background Terminal", lambda f: active(f, 1) and not prompt(f, 3))
        button("right")
        expect("minimized task disables Minimize", lambda f: task_item(f, 0, 2, "Minimize", False))
        keys("ret")
        expect("restore by menu", lambda f: prompt(f, 3) and active(f, 0))
        button("right")
        keys("x")
        expect("maximize Terminal from task menu", lambda f:
               text_at(f, 46, 14, "Terminal", 2, 0x152E40, 0xF1F7F4))
        button("right")
        expect("maximized task offers Restore size", lambda f: task_item(f, 0, 3, "Restore size"))
        keys("x")
        expect("restore Terminal from task menu", lambda f: prompt(f, 3) and active(f, 0))
        move(346, 738)
        expect("pointer dwell shows live task preview", lambda f: thumbnail(f, 1, "Counter"))
        move(406, 625)
        click()
        expect("preview activation", lambda f: active(f, 1) and not thumbnail(f, 1, "Counter"))
        move(397, 738)
        monitor.button("middle", True)
        move(205, 738)
        monitor.button("middle", False)
        expect("dragged off middle click cancels", lambda f: active(f, 1) and not active(f, 2))
        move(396, 738)
        button("middle")
        expect("middle click launches second Counter", lambda f: active(f, 2) and digit(f, "0", 32, 32))
        move(546, 739)
        expect("third task preview", lambda f: thumbnail(f, 2, "Counter"))
        move(655, 551)
        send("mouse_button 1")
        move(547, 619)
        send("mouse_button 0")
        expect("release outside preview close cancels", lambda f: active(f, 2) and digit(f, "0", 32, 32))
        move(551, 739)
        expect("preview reopened", lambda f: thumbnail(f, 2, "Counter"))
        move(655, 551)
        click()
        expect("preview closes only its own instance", lambda f: digit(f, "0") and active(f, 1),
               "Desktop reaped counter")
        move(64, 733)
        button("right")
        expect("right-click Start quick actions", lambda f: text_at(
            f, 80, 541, "Show desktop", 2, 0x102B40, 0xD1E8EF))
        keys("t")
        expect("Terminal quick action", lambda f: active(f, 2) and
               text_at(f, 120, 253, "$", 2, 0xE3EDF0, TERM))
        keys("alt-f4")
        expect("original tasks survived launcher actions", lambda f:
               prompt(f, 3) and digit(f, "0"), "Desktop reaped terminal")
        keys("meta_l-x d")
        expect("Win+X shows desktop", lambda f: not prompt(f, 3) and not digit(f, "0"))
        keys("meta_l-x")
        expect("quick menu describes restoration", lambda f: text_at(
            f, 26, 541, "Restore windows", 2, 0x102B40, 0xD1E8EF))
        keys("ret")
        expect("restore both tasks", lambda f: prompt(f, 3) and digit(f, "0"))
        keys("meta_l-i")
        expect("Settings launched for scale change", lambda f:
               text_at(f, 266, 164, "Settings", 2, 0x152E40, 0xF1F7F4))
        keys("down right right ret")
        expect("taskbar at 150%", lambda f: text_at(f, 870, 714, "US", 2, 0xEAF3F3, 0x183448, dpi=150))
        keys("alt-f4 meta_l-s c a l c")
        expect("Start search at 150%", lambda f:
               text_at(f, 123, 249, "Calculator", 2, 0xF0F8FB, 0x295064, dpi=150))
        capture("start-150")
        move(211, 257, 150)
        click()
        expect("scaled result click launches Calculator", lambda f:
               text_at(f, 870, 714, "US", 2, 0xEAF3F3, 0x183448, dpi=150) and
               pixel(f, 712, 750) == 0x7FE5C4)
        keys("alt-f4")
        expect("scaled Calculator closed", lambda f: check("reap").count("Desktop reaped calculator") == 2)

    def shortcut_checks():
        col = (width - 16) // 120 - 1
        dest = 68 + 120 * col
        sx, sy = width // 22, height // 7

        def sample(f, px, py, color, dpi=100):
            return pixel(f, pos(px, dpi), pos(py, dpi), width) == color

        def folder(f, column=0, row=0, dpi=100):
            return sample(f, 56 + column * 120, 47 + row * 94, 0xFFBD45, dpi)

        def selected(f, column, row=0, dpi=100):
            return sample(f, 20 + column * 120, 26 + row * 94, 0x255776, dpi)

        def title(f, left, top, name, dpi=100):
            return text_at(f, pos(left, dpi) + pos(44, dpi), pos(top, dpi) + pos(12, dpi),
                           name, 2, 0x152E40, 0xF1F7F4, stride=width, dpi=dpi)

        def notice(f, name):
            return text_at(f, (width - len(name) * 12) // 2, height - 100, name,
                           2, 0xEFFAFA, 0x102B40, stride=width)

        def capture(part):
            try:
                send(f"screendump desktop-{width}x{height}-{part}.png -f png")
            except ValueError as error:
                print(f"Optional preview unavailable: {error}")

        def right_click():
            monitor.button("right", True)
            monitor.button("right", False)

        def drag_to(dx, dy):
            send("mouse_button 1")
            move(dx, dy)
            send("mouse_button 0")

        if reboot:
            expect("restored icon grid and original keyboard focus", lambda f:
                   folder(f, col, 1) and not folder(f) and title(f, sx, sy, "Terminal"),
                   "Desktop loaded icon layout")
            keys("e c h o spc 1 spc shift-dot spc slash d a t a slash i c o n s dot c f g ret")
            expect("shell replaced layout file", lambda f:
                   text_at(f, sx + 42, sy + 132, "$", 2, 0xE3EDF0, TERM, stride=width))
            keys("meta_l-d shift-f10 s")
            expect("layout conflict retains foreign bytes", lambda f:
                   notice(f, "Layout file changed. Not saved.") and folder(f, col, 1))
            return

        expect("icons above unobstructed clients", lambda f: folder(f) and
               title(f, sx, sy, "Terminal") and sample(f, 185, 26, 0x22A591) and
               sample(f, 306, 28, 0xE0F4FF) and sample(f, 428, 40, 0x215B93) and
               sample(f, 548, 40, 0xFFFFFF), "Desktop ready")
        capture("icons")
        move(68, 40)
        click()
        expect("single click selects Files and defocuses Terminal", lambda f:
               selected(f, 0) and not title(f, sx, sy, "Terminal"))
        keys("right")
        expect("keyboard moves selection to Terminal", lambda f: selected(f, 1) and not selected(f, 0))
        keys("shift-tab shift-f10")
        expect("keyboard shortcut menu", lambda f: text_at(f, 84, 70, "Open", 2,
               0x102B40, 0xD1E8EF, stride=width))
        keys("esc")
        drag_to(sx + 122, sy + 150)
        expect("dropping on a window cancels movement", lambda f: folder(f) and selected(f, 0))
        move(68, 40)
        click()
        click()
        expect("double click launches Files", lambda f:
               title(f, (width - 620) // 2, (height - 470) // 2, "Files"))
        keys("alt-f4")
        expect("return to Terminal", lambda f: title(f, sx, sy, "Terminal"), "Desktop reaped browse")
        keys("meta_l-d")
        expect("Show desktop exposes icons", lambda f: folder(f) and not title(f, sx, sy, "Terminal"))
        send("mouse_button 1")
        move(dest, 134)
        expect("snap preview at empty cell", lambda f: folder(f, col, 1) and folder(f))
        keys("esc")
        send("mouse_button 0")
        expect("Esc cancels icon drag", lambda f: folder(f) and not folder(f, col, 1))
        move(68, 40)
        drag_to(188, 40)
        expect("swap two occupied cells", lambda f: folder(f, 1) and selected(f, 1)
               and sample(f, 65, 26, 0x22A591))
        move(190, 228)
        right_click()
        expect("desktop context menu", lambda f: text_at(f, 206, 243, "Arrange icons",
               2, 0x102B40, 0xD1E8EF, stride=width))
        capture("icon-menu")
        move(240, 248)
        click()
        expect("arrange via pointer release", lambda f: folder(f) and not folder(f, 1))
        keys("shift-f10 v")
        expect("hide desktop icons", lambda f: not folder(f))
        keys("shift-f10 v")
        expect("show via keyboard", folder)
        keys("shift-f10 s")
        expect("save initial layout", lambda f: notice(f, "Layout saved"))
        move(68, 40)
        drag_to(dest, 134)
        move(360, 242)
        expect("drop committed with clean origin", lambda f:
               folder(f, col, 1) and not folder(f) and selected(f, col, 1))
        keys("shift-f10 s")
        expect("replace saved layout", lambda f: notice(f, "Layout saved"))
        keys("home right right ret")
        expect("open Settings from reordered grid", lambda f:
               title(f, (width - 580) // 2, (height - 464) // 2, "Settings"))
        for dpi in (125, 150):
            keys("down right ret" if dpi == 125 else "right ret")
            w, h = width * 100 // dpi, height * 100 // dpi
            expect(f"desktop at {dpi}%", lambda f:
                   text_at(f, pos(w - 102, dpi), pos(h - 36, dpi), "US", 2, 0xEAF3F3, 0x183448,
                           stride=width, dpi=dpi))
        keys("alt-f4")
        expect("offscreen icon reflow without collisions", lambda f: folder(f, dpi=150) and
               sample(f, 185, 26, 0x22A591, 150), "Desktop reaped settings")
        move(102, 60, 150)
        right_click()
        expect("scaled shortcut context menu", lambda f: text_at(
            f, pos(84, 150), pos(55, 150), "Open", 2, 0x102B40, 0xD1E8EF, stride=width, dpi=150))
        capture("icons-150")
        keys("o")
        # Relaunch remembers the last normal position, clamped to the new work area.
        expect("menu opens Files at native DPI", lambda f:
               title(f, min((width - 620) // 2, w - 622), min((height - 470) // 2, h - 474),
                     "Files", 150))
        keys("alt-f4")
        expect("both Files instances reaped", lambda f: folder(f, dpi=150)
               and check("reap").count("Desktop reaped browse") == 2)

    def resize_checks():
        sx, sy = width // 22, height // 7

        def title(f, left=sx, top=sy, scale=100):
            return text_at(f, pos(left, scale) + pos(18, scale),
                           pos(top, scale) + pos(38, scale) + pos(14, scale),
                           "SceneOS", 2, 0x79E1C2, TERM, stride=width, dpi=scale)

        def shell(f, row, left=sx, top=sy):
            return (text_at(f, left + 42, top + 52 + row * 20, "$", 2, 0xE3EDF0, TERM, stride=width)
                    and pixel(f, left + 66, top + 68 + row * 20, width) == 0x79E1C2)

        def label_at(f, row, col, text, left=sx, top=sy):
            return text_at(f, left + 18 + 12 * col, top + 52 + 20 * row,
                           text, 2, 0xE3EDF0, TERM, stride=width)

        def maximum(f):
            return (title(f, 2, 2) and pixel(f, width - 9, height - 68, width) == TERM
                    and pixel(f, width // 2, height - 40, width) != TERM)

        def corner(dx, dy):
            move(sx + 614, sy + 410, sizing=True)
            send("mouse_button 1")
            move(sx + 614 + dx, sy + 410 + dy, sizing=True)
            expect("resize outline with the original client still visible", lambda f:
                   pixel(f, sx + 615 + dx, sy + 144, width) == 0x70F1CF and
                   pixel(f, sx + 620, sy + 144, width) != TERM and title(f))

        expect("Terminal opened at its preferred size", lambda f: title(f) and shell(f, 3),
               "Desktop ready")
        # Snap and maximize use the same original bounds until restore.
        split = (width - 8) // 2
        right = split + 6
        keys("meta_l-left")
        expect("Win+Left fills left work area", lambda f: title(f, 2, 2) and
               pixel(f, split - 3, height - 70, width) == TERM and
               pixel(f, split + 16, height - 70, width) != TERM)
        keys("meta_r-right")
        expect("right Win snaps right", lambda f: title(f, right, 2) and
               pixel(f, width - 12, height - 70, width) == TERM)
        keys("meta_l-up")
        expect("Win+Up maximized from snapped", maximum)
        keys("meta_l-down")
        expect("Win+Down restored original bounds", lambda f: title(f) and shell(f, 3))
        move(sx + 185, sy + 20)
        send("mouse_button 1")
        move(1, sy + 5)
        expect("drag to side previews split", lambda f: pixel(f, split + 1, 144, width) == 0x70F1CF)
        send("mouse_button 0")
        expect("side snap committed on release", lambda f: title(f, 2, 2) and
               pixel(f, split - 3, height - 70, width) == TERM)
        try:
            send(f"screendump desktop-{width}x{height}-snap.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("alt-spc r")
        expect("restore snapped frame via system menu", lambda f: title(f) and shell(f, 3))
        move(sx + 182, sy + 22)
        send("mouse_button 1")
        move(sx + 170, 1)
        send("mouse_button 0")
        expect("top edge maximized", maximum)
        keys("meta_l-down meta_l-down")
        expect("Win+Down again minimizes", lambda f: not title(f) and
               pixel(f, sx + 310, sy + 94, width) != TERM)
        keys("meta_l-1")
        expect("Win+1 restores pinned terminal", lambda f: title(f) and shell(f, 3))
        keys("alt-spc")
        expect("Alt+Space opens window controls", lambda f:
               text_at(f, sx + 16, sy + 38 + 49, "Move", 2, 0x102B40, 0xD1E8EF, stride=width))
        keys("down ret right down")
        expect("keyboard sizing draws the new boundary", lambda f:
               title(f) and pixel(f, sx + 623, sy + 144, width) == 0x70F1CF)
        keys("esc")
        expect("keyboard sizing cancelled", lambda f:
               title(f) and pixel(f, sx + 623, sy + 144, width) != 0x70F1CF)
        keys("alt-spc m right down ret")
        expect("keyboard move applied", lambda f: title(f, sx + 8, sy + 8))
        keys("alt-spc m left up ret")
        expect("keyboard move restored", title)
        keys("alt-spc s right ret")
        expect("keyboard size applied", lambda f:
               title(f) and pixel(f, sx + 620, sy + 144, width) == TERM)
        keys("alt-spc s right left left ret")
        expect("keyboard size reversed along the same edge", lambda f:
               title(f) and pixel(f, sx + 620, sy + 144, width) != TERM)
        move(sx + 162, sy + 20)
        monitor.button("right", True)
        monitor.button("right", False)
        expect("title right-click offered Maximize", lambda f:
               text_at(f, sx + 178, sy + 171, "Maximize", 2, 0x102B40, 0xF3F8F9, stride=width))
        move(sx + 212, sy + 182)
        expect("Maximize menu item hover", lambda f:
               pixel(f, sx + 175, sy + 181, width) == 0xD1E8EF)
        try:
            send(f"screendump desktop-{width}x{height}-window-menu.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        click()
        expect("window menu maximized the active client", maximum)
        keys("alt-spc r")
        expect("Alt+Space then R restored Terminal", lambda f: title(f) and shell(f, 3))
        keys("alt-spc n")
        expect("Alt+Space then N minimized Terminal", lambda f: not title(f))
        keys("alt-spc x")
        cx, cy = width - sx - 264, height // 3
        expect("fixed-size Counter disabled Maximize", lambda f:
               text_at(f, cx + 16, cy + 189, "Maximize", 2, 0x829399, 0xF3F8F9, stride=width))
        keys("esc alt-tab")
        expect("focus and content restored without leaking menu keys", lambda f: title(f) and shell(f, 3))
        keys("e c h o spc " + "a " * 50 + "e n d ret")
        expect("long command and output both wrapped", lambda f:
               label_at(f, 6, 0, "aaend") and shell(f, 7))
        corner(180, 96)
        keys("esc")
        send("mouse_button 0")
        expect("Esc discarded edge drag", lambda f:
               label_at(f, 6, 0, "aaend") and shell(f, 7) and
               pixel(f, sx + 795, sy + 144, width) != 0x70F1CF)
        corner(180, 96)
        send("mouse_button 0")
        expect("wider rows rejoined soft wraps and retained hard breaks", lambda f:
               label_at(f, 4, 50, "end") and shell(f, 5) and
               pixel(f, sx + 790, sy + 426, width) == TERM)
        move(sx + 734, sy + 20)
        expect("Maximize hover", lambda f: pixel(f, sx + 718, sy + 20, width) == 0xC6DFE6)
        send("mouse_button 1")
        expect("Maximize held", lambda f: pixel(f, sx + 718, sy + 20, width) == 0xA7C7D2)
        move(sx + 680, sy + 20)
        send("mouse_button 0")
        expect("release outside Maximize cancelled", lambda f: shell(f, 5))
        move(sx + 734, sy + 20)
        click()
        expect("maximized within the work area", lambda f: maximum(f) and shell(f, 5, 2, 2))
        keys("ret " * 13 + "e c h o spc 7 3 ret")
        expect("expanded Terminal kept more than seventeen rows", lambda f:
               maximum(f) and shell(f, 20, 2, 2) and label_at(f, 4, 50, "end", 2, 2) and
               label_at(f, 19, 0, "73", 2, 2))
        try:
            send(f"screendump desktop-{width}x{height}-maximized.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        move(width - 64, 21)
        click()
        expect("Restore returned to the custom size", lambda f:
               title(f) and shell(f, 20) and label_at(f, 19, 0, "73") and
               pixel(f, sx + 790, sy + 498, width) == TERM)
        move(sx + 200, sy + 20)
        click()
        click()
        expect("double-click title maximized", maximum)
        move(200, 21)
        click()
        click()
        expect("double-click restored position and content", lambda f:
               title(f) and shell(f, 20) and label_at(f, 19, 0, "73") and
               pixel(f, sx + 790, sy + 498, width) == TERM)
        move(sx - 1, sy - 1, sizing=True)
        send("mouse_button 1")
        move(sx + 11, sy + 11, sizing=True)
        send("mouse_button 0")
        expect("top left outer frame resized with opposite corner anchored", lambda f:
               title(f, sx + 12, sy + 12) and shell(f, 20, sx + 12, sy + 12) and
               pixel(f, sx + 790, sy + 506, width) == TERM and
               pixel(f, sx + 790, sy + 510, width) != TERM)
        move(sx + 13, sy + 13, sizing=True)
        send("mouse_button 1")
        move(sx + 1, sy + 1, sizing=True)
        send("mouse_button 0")
        expect("upper corner restored", lambda f: title(f) and shell(f, 20))
        move(sx + 794, sy + 506, sizing=True)
        send("mouse_button 1")
        move(sx + 614, sy + 410, sizing=True)
        send("mouse_button 0")
        expect("shrinking follows the newest prompt", lambda f: shell(f, 16) and not title(f))
        move(sx + 350, sy + 204)
        keys("pgup")
        expect("Page Up shows retained history and scroll marker", lambda f:
               title(f) and label_at(f, 6, 0, "aaend") and
               pixel(f, sx + 605, sy + 54, width) == 0x79E1C2)
        monitor.wheel("down")
        expect("wheel advanced three rows", lambda f: label_at(f, 3, 0, "aaend"))
        monitor.wheel("up")
        expect("wheel returned to oldest line", title)
        keys("pgdn")
        expect("Page Down follows the live shell", lambda f: shell(f, 16))
        keys("pgup e c h o spc 4 2 ret")
        expect("typing from scrollback returns to live output", lambda f:
               label_at(f, 15, 0, "42") and shell(f, 16))
        keys("e c h o spc 1 3 left up up")
        expect("second most recent nonempty command recalled", lambda f:
               text_at(f, sx + 66, sy + 372, "echo 73", 2, 0x79E1C2, TERM, stride=width)
               and pixel(f, sx + 150, sy + 388, width) == 0x79E1C2)
        keys("down")
        expect("newest history entry preserved", lambda f:
               text_at(f, sx + 66, sy + 372, "echo 42", 2, 0x79E1C2, TERM, stride=width))
        keys("down 2 ret")
        expect("restored the draft at the original insertion point", lambda f:
               label_at(f, 15, 0, "123") and shell(f, 16))
        keys("alt-spc x")
        expect("Alt+Space then X maximized Terminal", maximum)
        keys("f1 up ret")
        expect("Settings opened above maximized Terminal", lambda f:
               text_at(f, (width - 580) // 2 + 20, (height - 464) // 2 + 316, "Sessio",
                       2, 0x496374, 0xF8FAFB, stride=width))
        keys("down right ret alt-f4")
        expect("maximized Terminal adapted to 125% DPI", lambda f:
               pixel(f, width - 12, height - 86, width) == TERM and
               text_at(f, pos(2, 125) + pos(44, 125), pos(2, 125) + pos(12, 125),
                       "Terminal", 2, 0x152E40, 0xF1F7F4, stride=width, dpi=125))
        move(pos(180, 125), pos(20, 125), 125)
        send("mouse_button 1")
        move(pos(280, 125), pos(90, 125), 125)
        send("mouse_button 0")
        expect("dragged out of maximized state at 125%", lambda f:
               pixel(f, width - 12, height - 86, width) != TERM and
               pixel(f, pos(280, 125), pos(120, 125), width) == TERM)

    def mode_checks():
        margin = width // 22
        tx, ty = margin + 18, height // 7 + 52
        cx, cy = width - margin - 264, height // 3

        def counter(f, digit):
            return text_at(f, cx + 114, cy + 91, digit, 6, 0x162F45, PAPER, stride=width)

        def panel(f):
            return (text_at(f, 54, height - 36, "Start", 2, 0xF2F9FA, 0x133145, stride=width)
                    and text_at(f, width - 102, height - 36, "US", 2, 0xEAF3F3, 0x183448, stride=width))

        def mixed(f):
            return (text_at(f, tx, ty + 80, "Hi", 2, 0xE3EDF0, TERM, stride=width) and
                    text_at(f, tx + 24, ty + 80, "你好", 2, 0xE3EDF0, TERM, cells=2, stride=width))

        expect(f"{width}x{height} desktop, terminal, taskbar and counter", lambda f:
               pointer(f, x, y, width) and counter(f, "0") and panel(f) and
               text_at(f, tx + 24, ty + 60, "$", 2, 0xE3EDF0, TERM, stride=width), "Desktop ready")
        keys("e c h o spc shift-h i f9 n i h a o spc spc f9 ret")
        expect("mixed text at native resolution", mixed)
        def zoomed(frame, size, dpi=100):
            advance = size * 3 // 4
            columns = (616 - 36) // advance
            row = 4 + (len("Type help for commands. Try ls /bin") - 1) // columns
            y = 14 + row * (size + 4)
            start = pos(terminal_y, dpi) + pos(38, dpi)
            lx = 18
            for char, cells in zip("Hi你好", (1, 1, 2, 2)):
                x = pos(margin, dpi) + pos(lx, dpi)
                h = pos(y + size, dpi) - pos(y, dpi)
                w = pos(lx + cells * advance, dpi) - pos(lx, dpi)
                for j, expected in enumerate(outline_check.scanlines(char, w, h, 0xE3EDF0, TERM)):
                    offset = ((start + pos(y, dpi) + j) * width + x) * 3
                    if frame[offset:offset + len(expected)] != expected:
                        return False
                lx += cells * advance
            caret = start + pos(y + size + 4 + size, dpi)
            return pixel(frame, pos(margin, dpi) + pos(18 + 4 * advance, dpi), caret, width) == 0x79E1C2

        terminal_y = height // 7
        keys("ctrl-minus ctrl-minus")
        expect("minimum terminal font and caret", lambda f: zoomed(f, 14))
        keys("ctrl-equal ctrl-shift-equal")
        expect("Ctrl+= and Ctrl++ resized the terminal", lambda f: zoomed(f, 18))
        move(tx + 380, ty + 239)
        monitor.key("ctrl", True)
        time.sleep(0.08)
        monitor.wheel("up")
        expect("Ctrl+wheel over client", lambda f: zoomed(f, 20))
        monitor.wheel("down")
        monitor.key("ctrl", False)
        expect("reverse wheel zoom", lambda f: zoomed(f, 18))
        keys("ctrl-equal " * 6)
        expect("maximum size reflowed scrollback", lambda f: zoomed(f, 28))
        keys("ctrl-0")
        expect("Ctrl+0 restored default cell geometry", lambda f: mixed(f) and zoomed(f, 16))
        move(cx + 184, cy + 186)
        click()
        expect("counter incremented on the right", lambda f: counter(f, "1"))
        move(width - 2, height - 3)
        move(48, height - 24)
        click()
        expect("Start opened at the bottom", lambda f:
               text_at(f, 54, height - 36, "Start", 2, 0xF2F9FA, 0x295064, stride=width))
        keys("esc")
        move(width // 2, height - 105)
        expect("Start dismissed and clipped pointer restored", lambda f:
               mixed(f) and panel(f) and counter(f, "1") and
               pixel(f, width - 2, height - 3, width) != 0x091520)
        try:
            send(f"screendump {preview.name} -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")

        # A DPI-only change must refresh already committed clients. Check
        # outline coverage at the target pixel size, independent of theme.
        for dpi, before, after in ((125, "1", "2"), (150, "2", "3")):
            logical_w, logical_h = width * 100 // dpi, height * 100 // dpi
            terminal_y = min(terminal_y, logical_h - 474)
            cx, cy = min(cx, logical_w - 266), min(cy, logical_h - 300)
            left = pos(margin, dpi) + pos(18, dpi)
            top = pos(terminal_y, dpi) + pos(38, dpi) + pos(94, dpi)
            button_x = pos(cx, dpi) + pos(126, dpi)
            button_y = pos(cy, dpi) + pos(38, dpi) + pos(124, dpi)

            def native(f, digit):
                return (text_at(f, left, top, "Hi", 2, 0xE3EDF0, TERM, stride=width, dpi=dpi) and
                        text_at(f, left + pos(24, dpi), top, "你好", 2, 0xE3EDF0, TERM, cells=2,
                                stride=width, dpi=dpi) and
                        text_at(f, pos(cx, dpi) + pos(114, dpi), pos(cy, dpi) + pos(38, dpi) + pos(53, dpi),
                                digit, 6, 0x162F45, PAPER, stride=width, dpi=dpi))

            keys("f1 up ret")
            previous = dpi - 25
            sx = min((width - 580) // 2, width * 100 // previous - 582)
            sy = min((height - 464) // 2, height * 100 // previous - 468)
            expect(f"open Settings before {dpi}%", lambda f:
                   text_at(f, pos(sx, previous) + pos(20, previous),
                           pos(sy, previous) + pos(38, previous) + pos(278, previous), "Sessio",
                           2, 0x496374, 0xF8FAFB, stride=width, dpi=previous))
            keys("down right ret")
            expect(f"native {dpi}% taskbar", lambda f:
                   text_at(f, pos(logical_w - 102, dpi), pos(logical_h - 36, dpi),
                           "US", 2, 0xEAF3F3, 0x183448, stride=width, dpi=dpi))
            keys("alt-f4")
            expect(f"native {dpi}% mixed text and counter", lambda f: native(f, before))
            move(button_x - 1, button_y, dpi)
            click()
            move(button_x, button_y, dpi)
            click()
            expect(f"exact {dpi}% button boundary", lambda f: native(f, after))
            move(width // 2, height - pos(76, dpi), dpi)
            if dpi == 150:
                try:
                    send(f"screendump {native_preview.name} -f png")
                except ValueError as error:
                    print(f"Optional preview unavailable: {error}")

            move(pos(margin + 170, dpi), pos(terminal_y + 20, dpi), dpi)
            click()
            keys("ctrl-equal")
            expect(f"18 px mixed text with native {dpi}% cell edges", lambda f: zoomed(f, 18, dpi))
            if dpi == 150:
                try:
                    send(f"screendump desktop-{width}x{height}-zoom.png -f png")
                except ValueError as error:
                    print(f"Optional preview unavailable: {error}")
            keys("ctrl-0")
            expect(f"reset at {dpi}%", lambda f: zoomed(f, 16, dpi))
            # Give Counter its old stacking position before the next scale
            # change. At 1024x768 the enlarged Terminal covers that window.
            keys("alt-tab")
            expect(f"return to Counter at {dpi}%", lambda f: native(f, after))

    def usb_reconnect():
        def await_line(marker, count):
            while check(marker).count(marker) < count:
                time.sleep(0.025)

        def remove(name):
            count = check(name).count("USB detached port: ")
            monitor.remove_device(name)
            await_line("USB detached port: ", count + 1)

        def add(name, kind, port):
            marker = "USB HID keyboard port:" if name == "keyboard" else "USB HID "
            count = check(marker).count(marker)
            monitor.add_usb(name, kind, port)
            await_line(marker, count + 1)

        keys("caps_lock a")
        expect("USB caps lock and LED", lambda f: text_at(f, 112, 221, "A", 2, 0x79E1C2, TERM),
               "USB keyboard LED state: 2")
        keys("esc caps_lock")
        await_line("USB keyboard LED state: 0", 2)
        monitor.key("a", True)
        expect("USB repeat", lambda f: text_at(f, 112, 221, "aa", 2, 0x79E1C2, TERM))
        remove("keyboard")
        # There is no physical release report after removal.
        add("keyboard", "kbd", 1)
        await_line("USB keyboard LED state: 0", 3)
        keys("esc a")
        time.sleep(0.6)
        expect("USB keyboard reattached without stuck repeat", lambda f:
               text_at(f, 112, 221, "a", 2, 0x79E1C2, TERM) and pixel(f, 124, 237) == 0x79E1C2)
        keys("esc")
        # Detach with a held button and check that releasing it terminates
        # the drag even before the replacement device reports motion.
        move(824, 275)
        monitor.button("left", True)
        time.sleep(0.12)
        remove("pointer")
        add("pointer", usb, 2)
        move(512, 384)
        expect("USB reconnect cancelled held drag", lambda f: digit(f, "0") and pointer(f, x, y))
        keys("alt-tab")
        expect("terminal refocused after USB hotplug", lambda f: prompt(f, 3))

    def direction_checks():
        mint, ink, selected = 0x79E1C2, 0x142E40, 0xD8F2EB
        paper, selection = 0xF8FAFB, 0x275573

        def shape(frame, x, y, codes, color=mint, bg=TERM, size=16):
            for code in codes:
                width = size * 3 // 4 * (2 if 0xFEF5 <= code <= 0xFEFC else 1)
                for row in range(size):
                    source_row = ((row + 1) * 16 - 1) // size
                    bits = plane[code * 32 + source_row]
                    for col in range(width):
                        src = ((col + 1) * 8 - 1) // width
                        expected = color if bits & (128 >> src) else bg
                        if pixel(frame, x + col, y + row) != expected:
                            return False
                x += width
            return True

        def narrow(frame, x, y, code):
            return all(pixel(frame, x + col + 2, y + row) ==
                       (mint if plane[code * 32 + row] & (128 >> col) else TERM)
                       for row in range(16) for col in range(8))

        def enter(c):
            keys("ctrl-shift-u " + " ".join(f"{c:x}") + " ret")

        salam = [0xFEE1, 0xFEFC, 0xFEB3]
        keys("e c h o spc f8 f8 f8")
        layout("AR")
        keys("s b l")
        expect("joined salam with lam-alef", lambda f:
               shape(f, 172, 221, salam) and pixel(f, 172, 237) == mint)
        keys("ctrl-equal")
        expect("scaled lam-alef and RTL caret", lambda f:
               shape(f, 181, 227, salam, size=18) and pixel(f, 181, 245) == mint)
        move(232, 234)
        send("mouse_button 1")
        move(181, 234)
        send("mouse_button 0")
        move(580, 432)
        expect("odd cell width selection", lambda f: shape(f, 181, 227, salam, mint, selection, 18))
        keys("ctrl-0")
        expect("reset kept Arabic selection", lambda f: shape(f, 172, 221, salam, mint, selection))
        move(219, 228)
        send("mouse_button 1")
        move(172, 228)
        send("mouse_button 0")
        move(580, 432)
        expect("mouse selected Arabic in visual order", lambda f: shape(f, 172, 221, salam, mint, selection))
        keys("ctrl-c esc f8 e c h o spc ctrl-v f8 f8 f8")
        expect("mouse copied logical Arabic characters", lambda f: shape(f, 172, 221, salam))
        keys("left left")
        expect("caret inside lam-alef", lambda f: pixel(f, 196, 237) == mint)
        keys("delete")
        expect("remove only alef and rejoin", lambda f:
               shape(f, 172, 221, [0xFEE2, 0xFEE0, 0xFEB3]) and pixel(f, 184, 237) == mint)
        keys("h end shift-left shift-left shift-left shift-left ctrl-shift-c")
        expect("logical selection on a visual run", lambda f:
               shape(f, 172, 221, salam, mint, selection))
        keys("end f8 spc shift-dot spc slash d a t a slash ctrl-v")
        expect("Arabic clipboard into shell path", lambda f: shape(f, 328, 221, salam))
        keys("ret")
        expect("redirected Arabic bytes", lambda f: prompt(f, 4))
        keys("c a t spc slash d a t a slash ctrl-v ret")
        expect("Arabic read from disk", lambda f:
               prompt(f, 6) and shape(f, 64, 261, salam, 0xE3EDF0))
        keys("e c h o spc ctrl-v spc 1 2")
        expect("numbers in mixed writing directions", lambda f:
               text_at(f, 172, 281, "12 ", 2, mint, TERM) and shape(f, 208, 281, salam))
        keys("left shift-left shift-left")
        expect("one selection in two visual pieces", lambda f:
               text_at(f, 172, 281, "1", 2, mint, selection)
               and text_at(f, 184, 281, "2", 2, mint, TERM)
               and text_at(f, 196, 281, " ", 2, mint, selection)
               and shape(f, 208, 281, [0xFEE1], mint, TERM)
               and shape(f, 220, 281, [0xFEFC, 0xFEB3]))
        keys("ctrl-shift-c end spc ctrl-v")
        expect("copied logical space and one", lambda f:
               text_at(f, 172, 281, "1  12 ", 2, mint, TERM))
        keys("backspace backspace backspace")
        keys("end spc")
        enter(0x5D0)
        enter(0x5D1)
        keys("shift-9 1 2 shift-0")
        enter(0x5D2)
        expect("mirrored brackets and Hebrew", lambda f:
               narrow(f, 172, 281, 0x5D2) and text_at(f, 184, 281, "(12)", 2, mint, TERM)
               and narrow(f, 232, 281, 0x5D1) and narrow(f, 244, 281, 0x5D0))
        try:
            send("screendump desktop-bidi.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("esc a")
        enter(0x202E)
        keys("1 2")
        expect("visible directional control in shell", lambda f:
               han_at(f, 124, 281, "\u202e", mint) and text_at(f, 148, 281, "12", 2, mint, TERM))
        keys("esc f8 f8 f8 f shift-q f")
        expect("transparent vowel and connected baseline", lambda f:
               shape(f, 112, 281, [0xFE90]) and pixel(f, 130, 283) == mint and
               all(pixel(f, col, 291) == mint for col in range(122, 127)))
        keys("esc f")
        enter(0x200D)
        expect("ZWJ requests joining form at line edge", lambda f:
               shape(f, 112, 281, [0xFE91]))
        keys("esc shift-b spc shift-g spc shift-t spc b")
        expect("all four lam-alef keys", lambda f:
               shape(f, 112, 281, [0xFEFB]) and shape(f, 148, 281, [0xFEF9])
               and shape(f, 184, 281, [0xFEF7]) and shape(f, 220, 281, [0xFEF5]))
        keys("esc f")
        enter(0x200C)
        keys("f")
        expect("ZWNJ breaks joining", lambda f: shape(f, 112, 281, [0xFE8F, 0xFE8F]))
        keys("esc f8 f1 down down down ret")
        expect("Files displays Arabic name", lambda f: shape(f, 367, 290, salam, ink, selected))
        keys("ret")
        expect("Arabic preview", lambda f: shape(f, 224, 273, salam, ink, paper))
        keys("esc f2 end left left")
        expect("Files cursor inside ligature", lambda f:
               shape(f, 260, 385, salam, ink, 0xFFFFFF) and pixel(f, 284, 403) == 0x007D76)
        keys("ctrl-c f8 f8 f8 f f f")
        joined = [0xFE90, 0xFE92, 0xFE91]
        expect("initial medial final forms", lambda f:
               shape(f, 260, 385, joined, ink, 0xFFFFFF) and pixel(f, 260, 403) == 0x007D76)
        keys("f8 ret")
        expect("renamed Arabic path", lambda f: shape(f, 367, 290, joined, ink, selected))
        keys("alt-f4")
        expect("Files released Arabic path", lambda f: prompt(f, 6), "Desktop reaped browse")

    def phrase_checks():
        mint, ink, selected = 0x79E1C2, 0x142E40, 0xD8F2EB

        def word(f, text, position=0, full=True):
            return han_at(f, 276 + position * 148, 625, text, 0xF2F9FA,
                          0x246487 if full else 0x23425D)

        keys("e c h o spc f9 n i h a o s h i j i e")
        expect("first word with unread suffix", lambda f:
               word(f, "你好", full=False) and first_item(f, "你"))
        keys("6")
        expect("remaining word and uncommitted prefix", lambda f:
               word(f, "世界") and word(f, "师姐", 1) and
               han_at(f, 246, 592, "你好", 0x7FE5C4, 0x112F43) and pixel(f, 172, 237) == mint)
        try:
            send("screendump desktop-phrases.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("backspace")
        expect("undo a whole word", lambda f: word(f, "你好", full=False) and first_item(f, "你"))
        move(353, 628)
        click()
        expect("pointer selection advances by two syllables", lambda f: word(f, "世界"))
        keys("6 f9")
        expect("one complete phrase committed", lambda f:
               han_at(f, 172, 221, "你好世界", mint) and pixel(f, 268, 237) == mint)
        move(830, 557)
        keys("spc shift-dot spc slash d a t a slash f9 c a o z u o x i t o n g")
        expect("four-character word ranked ahead of prefix", lambda f:
               word(f, "操作系统") and word(f, "操作", 1, False))
        keys("6 f9 ret")
        expect("shell redirected to phrase filename", lambda f: prompt(f, 4))
        keys("f9 s h i s h i")
        expect("homophones ranked by frequency", lambda f:
               word(f, "实施") and word(f, "事实", 1) and word(f, "试试", 2))
        keys("pgdn")
        expect("independent word page", lambda f: word(f, "实时") and first_item(f, "是"))
        move(711, 628)
        click()
        expect("previous word page by mouse", lambda f: word(f, "实施"))
        keys("7")
        expect("second homophone", lambda f: han_at(f, 112, 241, "事实", mint))
        keys("esc x i apostrophe a n")
        expect("explicit syllable boundary", lambda f: word(f, "西安") and first_item(f, "西"))
        keys("esc f9 f1 down down down ret")
        expect("Files opened phrase path", lambda f: han_at(f, 367, 290, "操作系统", ink, selected))
        keys("ret")
        expect("phrase payload in Files", lambda f: han_at(f, 224, 273, "你好世界", ink, 0xF8FAFB))
        keys("esc f2")
        expect("F2 highlights the original phrase", lambda f:
               han_at(f, 260, 385, "操作系统", 0xFFFFFF, 0x275573))
        keys("ctrl-c f9 b e i j i n g")
        expect("alternates in rename editor", lambda f: word(f, "北京") and word(f, "背景", 1))
        move(511, 624)
        click()
        expect("click second word", lambda f: han_at(f, 260, 385, "背景", ink, 0xFFFFFF))
        keys("f9 ret")
        expect("word filename persisted", lambda f: han_at(f, 367, 290, "背景", ink, selected))
        keys("alt-f4")
        expect("Files released phrase path", lambda f: prompt(f, 4), "Desktop reaped browse")

    def codepoint_checks():
        # Independent records from Unifont 16.0.04, before the SG01 conversion.
        glyphs = {
            0x10400: "000000003c4202023e424242423c0000",
            0x1F680: "000078004600413040c820442026113808a00c4813a411030948062402120010",
            0x20000: "0000fffe008000800080008000803f802000200020002000200020003ffc0000",
            0x30000: "0000fffe01000100010001000100010001000100010001000120014001800100",
        }
        mint, ink = 0x79E1C2, 0x142E40

        def match(f, x, y, values, fg=mint, bg=TERM, dot=1):
            for value in values:
                rows = bytes.fromhex(glyphs[value])
                size = len(rows) // 16
                for row in range(16):
                    for col in range(8 * size):
                        bit = rows[row * size + col // 8] & (0x80 >> (col % 8))
                        if pixel(f, x + (2 * size + col) * dot, y + row * dot) != (fg if bit else bg):
                            return False
                x += 12 * size * dot
            return True

        def start(value):
            keys("ctrl-shift-u " + " ".join(f"{value:x}"))

        start(0xD800)
        keys("ret")
        expect("surrogate refused without submitting a line", lambda f:
               prompt(f, 3) and text_at(f, 444, 639, "D800", 2, 0xFFB699, 0x112F43))
        keys("esc f9 n i")
        candidate("你")
        start(0x1F680)
        expect("hex preview replaces Pinyin composition", lambda f:
               match(f, 666, 648, [0x1F680], 0xF2F9FA, 0x276255, dot=2))
        try:
            send("screendump desktop-unicode.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("alt-tab alt-tab f9")
        expect("focus change cancelled entry", lambda f: prompt(f, 3) and pixel(f, 298, 640) != 0x112F43)
        keys("e c h o spc")
        start(0x10400)
        keys("ret")
        start(0x1F681)
        keys("backspace 0")
        expect("edited preview", lambda f: match(f, 666, 648, [0x1F680], 0xF2F9FA, 0x276255, dot=2))
        move(709, 659)
        click()
        pair = [0x10400, 0x1F680]
        expect("one narrow and one wide scalar", lambda f:
               match(f, 172, 221, pair) and pixel(f, 208, 237) == mint)
        keys("shift-left ctrl-shift-c")
        expect("whole four-byte scalar selected", lambda f:
               match(f, 184, 221, [0x1F680], mint, 0x275573))
        keys("end spc shift-dot spc slash d a t a slash ctrl-v ret")
        expect("supplementary filename written", lambda f: prompt(f, 4))
        keys("c a t spc slash d a t a slash ctrl-v ret")
        expect("mixed widths read from disk", lambda f:
               prompt(f, 6) and match(f, 64, 261, pair, 0xE3EDF0))
        keys("f1 down down down ret")
        expect("Files lists supplementary name", lambda f:
               match(f, 367, 290, [0x1F680], ink, 0xD8F2EB))
        keys("ret")
        expect("Files UTF-8 text preview", lambda f: match(f, 224, 273, pair, ink, 0xF8FAFB))
        keys("esc f2 backspace")
        start(0x20000)
        keys("spc")
        start(0x30000)
        keys("ret")
        planes = [0x20000, 0x30000]
        expect("supplementary ideographs in editor", lambda f:
               match(f, 260, 385, planes, ink, 0xFFFFFF) and pixel(f, 308, 403) == 0x007D76)
        keys("ret")
        expect("supplementary name committed", lambda f:
               match(f, 367, 290, planes, ink, 0xD8F2EB))
        keys("f2 end e")
        start(0x301)
        keys("ret")
        expect("Files composes for display", lambda f:
               text_at(f, 308, 385, "é", 2, ink, 0xFFFFFF) and pixel(f, 320, 403) == 0x007D76)
        keys("left delete")
        expect("Files deletes a whole grapheme", lambda f:
               pixel(f, 308, 403) == 0x007D76 and text_at(f, 308, 385, " ", 2, ink, 0xFFFFFF))
        keys("e")
        start(0x301)
        keys("ret ret")
        expect("decomposed filename", lambda f:
               match(f, 367, 290, planes, ink, 0xD8F2EB)
               and text_at(f, 415, 290, "é", 2, ink, 0xD8F2EB))
        keys("alt-f4")
        expect("Files closed", lambda f: prompt(f, 6), "Desktop reaped browse")
        keys("e c h o spc e")
        start(0x301)
        keys("ret shift-left ctrl-shift-c")
        expect("one selected cell for the accented letter", lambda f:
               text_at(f, 172, 281, "é", 2, mint, 0x275573) and pixel(f, 172, 297) == mint)
        keys("backspace")
        expect("backspace removed base and mark", lambda f:
               pixel(f, 172, 297) == mint and text_at(f, 172, 281, " ", 2, mint, TERM))
        keys("ctrl-v spc shift-dot spc slash d a t a slash 1 ret")
        expect("original bytes sent through the clipboard and shell", lambda f: prompt(f, 7))
        keys("c a t spc slash d a t a slash 1 ret")
        expect("composed rendering of decomposed disk text", lambda f:
               prompt(f, 9) and text_at(f, 64, 321, "é", 2, 0xE3EDF0, TERM))
        keys("e c h o spc")
        for jamo in (0x1100, 0x1161, 0x11A8):
            start(jamo)
            keys("ret")
        expect("three Korean jamo use one wide syllable", lambda f:
               han_at(f, 172, 341, "각", mint) and pixel(f, 196, 357) == mint)
        keys("left delete")
        expect("delete removed one Hangul syllable", lambda f:
               pixel(f, 172, 357) == mint and text_at(f, 172, 341, "  ", 2, mint, TERM))
        for value in (0x1F680, 0x200D, 0x1F680):
            start(value)
            keys("spc")
        expect("joined pictographs use two bitmaps", lambda f:
               match(f, 172, 341, [0x1F680] * 2) and pixel(f, 220, 357) == mint)
        keys("backspace")
        expect("joined pictographs removed in one edit", lambda f:
               pixel(f, 172, 357) == mint and text_at(f, 172, 341, "    ", 2, mint, TERM))

    def settings_checks():
        def sample(f, x, y, scale):
            return pixel(f, pos(x, scale), pos(y, scale))

        def text(f, x, y, s, scale, ink, bg, origin=None):
            # Frames and client canvases each start on a physical pixel.
            # Check every coverage value at 15x20 / 18x24, including pixels
            # skipped by the old nearest-neighbour scaling test.
            if origin:
                ox, oy = origin
                x = pos(ox, scale) + pos(x - ox, scale)
                y = pos(oy, scale) + pos(38, scale) + pos(y - oy - 38, scale)
            else:
                x, y = pos(x, scale), pos(y, scale)
            return text_at(f, x, y, s, 2, ink, bg, dpi=scale)

        def open_settings():
            keys("f1 up ret")

        def night(f):
            return pixel(f, 0, 0) == 0x101B38

        def moved(f, px, py, scale):
            return pointer(f, px, py, dpi=scale)

        if reboot:
            expect("saved theme, scale and German layout", lambda f: night(f) and
                   text(f, 580, 476, "DE", 150, 0xEAF3F3, 0x183448) and
                   text(f, 73, 150, "$", 150, 0xE3EDF0, 0x091524), "Desktop loaded preferences")
            keys("y")
            expect("restored German layout typed z", lambda f:
                   text(f, 97, 150, "z", 150, 0x93E4FF, 0x091524))
            keys("esc")
            open_settings()
            expect("saved state in Settings", lambda f:
                   text(f, 71, 340, "Saved", 150, 0xBBD4E5, 0x16263A))
            keys("up up end alt-f4")
            expect("scaled close confirmation", lambda f:
                   text(f, 101, 179, "Save changes", 150, 0xF2F9FF, 0x16263A))
            move(256, 444, 150)
            click()
            expect("Save in dialog applied and closed Settings", lambda f:
                   text(f, 73, 150, "$", 150, 0xE3EDF0, 0x091524), "Desktop reaped settings")
            open_settings()
            expect("saved Fast pointer visible on reopen", lambda f:
                   text(f, 71, 340, "Saved", 150, 0xBBD4E5, 0x16263A) and
                   sample(f, 495, 300, 150) == 0x136A68)
            keys("up left ret right ret")
            expect("defaults applied without saving", lambda f: not night(f) and
                   text_at(f, 922, 732, "US", 2, 0xEAF3F3, 0x183448))
            keys("alt-tab e c h o spc 1 spc shift-dot spc slash d a t a slash s c e n e dot c f g ret")
            # Windows keep their logical position when a larger workspace opens.
            def resumed(f):
                return (text_at(f, 73, 170, "$", 2, 0xE3EDF0, TERM) and
                        pixel(f, 97, 186) == 0x79E1C2)

            expect("shell replaced configuration", resumed)
            keys("alt-tab s")
            expect("refused to overwrite foreign data", lambda f:
                   text_at(f, 71, 340, "File c", 2, 0xAE3C20, 0xF8FAFB))
            keys("up left alt-f4")
            expect("dirty Settings requests confirmation", lambda f:
                   text_at(f, 101, 179, "Save changes", 2, 0x142E40, 0xF8FAFB))
            keys("ctrl-s")
            expect("close with conflict kept the applied session open", lambda f:
                   text_at(f, 71, 340, "File c", 2, 0xAE3C20, 0xF8FAFB) and
                   pixel(f, 230, 300) == 0x136A68)
            keys("alt-f4")
            expect("restored default desktop", resumed, "Desktop reaped settings")
            return

        open_settings()
        expect("initial Settings state", lambda f:
               text_at(f, 242, 468, "Sessio", 2, 0x496374, 0xF8FAFB))
        move(548, 269)
        expect("Settings option hover", lambda f: pixel(f, 532, 261) == 0xE0F3F0)
        send("mouse_button 1")
        expect("pressed Night still pending", lambda f:
               pixel(f, 532, 261) == 0xB7DEDB and text_at(f, 242, 468, "Sessio", 2, 0x496374, 0xF8FAFB))
        move(512, 384)
        send("mouse_button 0")
        expect("Settings release outside leaves state clean", lambda f:
               text_at(f, 242, 468, "Sessio", 2, 0x496374, 0xF8FAFB)
               and pixel(f, 532, 261) == 0xE4EDF2)
        def draft(f):
            return (text_at(f, 242, 468, "Unsaved", 2, 0x496374, 0xF8FAFB) and
                    pixel(f, 532, 261) == 0x136A68 and not night(f))

        def confirm(f):
            return text_at(f, 272, 307, "Save changes", 2, 0x142E40, 0xF8FAFB)

        keys("end f8 f9")
        expect("external layout and Pinyin merged without losing Theme", lambda f:
               draft(f) and pixel(f, 496, 342) == 0x136A68 and pixel(f, 532, 390) == 0x136A68)
        keys("alt-f4 alt-f4")
        expect("repeated close kept default Cancel", lambda f:
               confirm(f) and pixel(f, 615, 438) == 0x136A68)
        try:
            send("screendump desktop-confirm.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("ret")
        expect("default Cancel preserved the draft", draft)
        move(781, 169)
        click()
        expect("caption close prompted", confirm)
        move(336, 423)
        send("mouse_button 1")
        move(514, 423)
        send("mouse_button 0")
        expect("drag from Save to Discard did neither", confirm)
        keys("esc")
        expect("Esc dismissed only the dialog", draft)
        keys("home")
        expect("returning to applied Theme clears dirty state", lambda f:
               text_at(f, 242, 468, "Session", 2, 0x496374, 0xF8FAFB))
        keys("spc f8 f8 f8")
        expect("Space changed Theme while layout returned to US", lambda f:
               draft(f) and pixel(f, 398, 342) == 0x136A68 and pixel(f, 398, 390) == 0x136A68)
        keys("meta_l-down meta_l-t end shift-f10 c")
        expect("task close restored minimized Settings before prompting", confirm)
        keys("shift-tab spc")
        expect("discard kept the session unchanged", lambda f:
               not night(f) and text_at(f, 922, 732, "US", 2, 0xEAF3F3, 0x183448)
               and not confirm(f), "Desktop reaped settings")
        move(512, 384)
        open_settings()
        expect("clean Settings after Discard", lambda f:
               text_at(f, 242, 468, "Session", 2, 0x496374, 0xF8FAFB))
        keys("right esc")
        expect("Esc reverted option changes", lambda f:
               pixel(f, 398, 261) == 0x136A68 and
               text_at(f, 242, 468, "Session", 2, 0x496374, 0xF8FAFB))
        keys("right down right down left left down right down left ret")
        expect("night theme, Pinyin and 125 percent scale", lambda f: night(f) and
               text(f, 717, 578, "PIN", 125, 0xEAF3F3, 0x183448) and
               text(f, 242, 462, "Sessio", 125, 0xBBD4E5, 0x16263A, (222, 146)) and
               moved(f, 512, 384, 125))
        if usb == "tablet":
            monitor.absolute(592, 384)
            expect("absolute pointer ignores relative speed", lambda f:
                   moved(f, 592, 384, 125) and sample(f, 409, 307, 125) != 0x091520)
            px, py = 867, 645
            monitor.absolute(px, py)
        else:
            send("mouse_move 80 0")
            expect("half-speed pointer on scaled desktop", lambda f:
                   moved(f, 552, 384, 125) and sample(f, 409, 307, 125) != 0x091520)
            px, py = 552, 384
            while (px, py) != (867, 645):
                dx, dy = min(40, 867 - px), min(40, 645 - py)
                send(f"mouse_move {2 * dx} {2 * dy}")
                px += dx
                py += dy
        expect("scaled Save hit test", lambda f: moved(f, px, py, 125))
        click()
        expect("first save by click", lambda f:
               text(f, 242, 462, "Saved", 125, 0xBBD4E5, 0x16263A, (222, 146)))
        try:
            send("screendump desktop-settings.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("up right up left up up right ctrl-s")
        expect("existing configuration updated at 150 percent", lambda f:
               text(f, 120, 360, "Saved", 150, 0xBBD4E5, 0x16263A) and
               text(f, 580, 476, "DE", 150, 0xEAF3F3, 0x183448))
        if virgl:
            keys("f6")
            expect("night projection at 150 percent", lambda f:
                   pixel(f, 0, 0) == 0x0B1B30 and pixel(f, 855, 380) == 0x091524 and
                   moved(f, px, py, 150), "virtio-gpu: VirGL perspective frame complete")
            if usb == "tablet":
                monitor.absolute(px, 385)
            else:
                for delta in (-80, -80, -80, -20):
                    send(f"mouse_move 0 {delta}")
            expect("scaled pointer on tilted Terminal", lambda f: moved(f, px, 385, 150))
            click()
            expect("scaled hit raised Terminal", lambda f:
                   text(f, 88, 150, "$", 150, 0xE3EDF0, 0x091524))
            keys("alt-tab")
            expect("settings focus after scaled hit", lambda f:
                   text(f, 120, 360, "Saved", 150, 0xBBD4E5, 0x16263A))
            py = 385
        if endpoint:
            gpu_check.reset(monitor, endpoint, firmware=firmware, disconnect=lose_renderer)
            if usb == "tablet":
                monitor.absolute(px - 30, py)
            else:
                # The second save restored normal pointer speed.
                send("mouse_move -30 0")
            expect("scaled pointer and saved settings after GPU interruption", lambda f:
                   moved(f, px - 30, py, 150) and not moved(f, px, py, 150) and
                   text(f, 120, 360, "Saved", 150, 0xBBD4E5, 0x16263A), recovery_marker)
        keys("alt-f4")
        expect("Settings closed, Terminal rethemed", lambda f:
               text(f, 88, 150, "$", 150, 0xE3EDF0, 0x091524), "Desktop reaped settings")
        keys("e c h o spc 5 ret")
        expect("scaled terminal damage and shell output", lambda f:
               text(f, 64, 170, "5", 150, 0xE3EDF0, 0x091524))
        keys("f1 down down down ret")
        expect("Files registered with the night palette", lambda f:
               text(f, 196, 162, "SCENE.CF", 150, 0xF2F9FF, 0x285467, (31, 21)))
        keys("alt-f4")
        expect("night Files closed", lambda f:
               text(f, 64, 170, "5", 150, 0xE3EDF0, 0x091524), "Desktop reaped browse")

    def drag_checks():
        ink, paper, selected = 0x142E40, 0xF8FAFB, 0xD8F2EB
        warn, teal = 0xAE3C20, 0x136A68

        def path(f, x, y, text):
            return text_at(f, x, y, text, 2, ink, paper)

        def row(f, index, name, bg=selected):
            return text_at(f, 367, 290 + index * 37, name, 2, ink, bg)

        def drag(sx, sy, dx, dy, *, valid=True, cancel=False):
            move(sx, sy)
            send("mouse_button 1")
            move(dx, dy)
            expect("drag target badge", lambda f: pixel(f, dx + 17, dy + 18) ==
                   (0x007D76 if valid else warn))
            if cancel:
                keys("esc")
            send("mouse_button 0")

        keys("e c h o spc 5 spc shift-dot spc slash d a t a slash "
             "shift-apostrophe 1 spc 2 shift-apostrophe ret")
        keys("e c h o spc 3 spc shift-dot spc slash d a t a slash 3 ret")
        keys("m k d i r spc slash d a t a slash a spc slash d a t a slash b ret")
        expect("shell created two files and folders", lambda f: prompt(f, 6))
        keys("c a t f1 down down down ret")
        expect("source list", lambda f: row(f, 0, "1 2") and row(f, 3, "B", 0xFFFFFF))
        drag(469, 294, 915, 365, valid=False)
        # The Files shadow overlaps the first glyph column of Counter.
        expect("Counter ignored drag", lambda f: row(f, 0, "1 2") and
               pixel(f, 932, 383) == PAPER and text_at(f, 828, 347, "0", 6, 0x162F45, PAPER, skip=6))
        drag(469, 294, 112, 407)
        expect("Terminal inserted one quoted word", lambda f:
               text_at(f, 160, 281, '"/data/1 2"', 2, 0x79E1C2, TERM)
               and pixel(f, 292, 297) == 0x79E1C2)
        keys("ret")
        expect("explicit Enter read dropped path", lambda f: prompt(f, 8) and text_at(f, 828, 347, "0", 6, 0x162F45, PAPER, skip=6)
               and text_at(f, 64, 301, "5", 2, 0xE3EDF0, TERM))
        keys("alt-tab")
        expect("Files regained focus", lambda f: row(f, 0, "1 2"))
        drag(469, 294, 494, 370, cancel=True)
        expect("Esc released capture", lambda f: row(f, 0, "1 2") and pixel(f, 511, 388) != 0x007D76)
        drag(469, 294, 494, 370)
        expect("drop requires review", lambda f: path(f, 296, 273, "/data/1 2") and
               path(f, 296, 296, "/data/A/1 2"))
        keys("alt-tab e c h o spc 4 spc shift-dot spc slash d a t a slash 3 ret")
        expect("other process changed volume", lambda f: prompt(f, 9))
        keys("alt-tab c")
        expect("stale transfer rejected", lambda f: text_at(f, 332, 517, "Files", 2, warn, paper))
        drag(469, 294, 494, 370)
        expect("fresh copy reviewed", lambda f: path(f, 296, 296, "/data/A/1 2"))
        move(265, 504)
        click()
        expect("copied on confirmation", lambda f: text_at(f, 332, 517, "Copy", 2, teal, paper))
        drag(469, 294, 494, 370)
        expect("existing destination protected", lambda f:
               text_at(f, 332, 517, "alre", 2, warn, paper))
        keys("f1 down down down ret")
        expect("second Files ready", lambda f: text_at(f, 399, 322, "1 2", 2, ink, selected))
        keys("end ret")
        expect("empty B folder", lambda f: text_at(f, 376, 236, "/data/B", 2, ink, 0xFFFFFF))
        move(455, 200)
        send("mouse_button 1")
        move(623, 200)
        send("mouse_button 0")
        expect("two Files lists visible", lambda f: text_at(f, 544, 236, "/data/B", 2, ink, 0xFFFFFF))
        drag(357, 333, 921, 408)
        expect("cross-process destination review", lambda f: path(f, 496, 305, "/data/3")
               and path(f, 496, 328, "/data/B/3"))
        try:
            send("screendump desktop-drag.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("m")
        expect("cross-window move", lambda f: text_at(f, 567, 322, "3", 2, ink, selected))
        keys("ctrl-c backspace down ret ctrl-v")
        expect("Ctrl+C and Ctrl+V require review", lambda f: path(f, 496, 328, "/data/A/3"))
        keys("esc backspace end ret ctrl-shift-c backspace down ret ctrl-v")
        expect("clipboard copy to the open directory", lambda f: path(f, 496, 328, "/data/A/3"))
        keys("c")
        expect("copied from B into A", lambda f: text_at(f, 532, 549, "Copy", 2, teal, paper))
        keys("alt-f4 f5")
        expect("source refreshed after transfer", lambda f: row(f, 1, "A"), "Desktop reaped browse")
        drag(469, 370, 494, 333)
        expect("folder move only", lambda f: path(f, 296, 296, "/data/A/B") and
               pixel(f, 230, 496) == paper)
        keys("c")
        expect("copy does not move a folder", lambda f: path(f, 296, 296, "/data/A/B"))
        keys("m")
        expect("moved directory tree", lambda f: text_at(f, 332, 517, "M", 2, teal, paper))
        keys("alt-f4")
        expect("both Files processes reaped", lambda f: prompt(f, 9)
               and check("reap").count("Desktop reaped browse") == 2)

    def clipboard_checks():
        mint, white, selected = 0x79E1C2, 0xE3EDF0, 0x275573

        def calc(f, value):
            return text_at(f, 648 - len(value) * 18, 240, value, 3, 0x152E40, 0xEDF2F5)

        keys("1 2 2 shift-equal 3 shift-left shift-left shift-left")
        expect("partial selection", lambda f: text_at(f, 136, 221, "2+3", 2, mint, selected))
        keys("ctrl-shift-c f1 down down ret")
        expect("Calculator opened", lambda f: calc(f, "0"))
        keys("ctrl-v")
        expect("expression pasted without evaluation", lambda f: calc(f, "2+3"))
        keys("ret")
        expect("explicit evaluation", lambda f: calc(f, "5"))
        keys("ctrl-c alt-f4 ctrl-v")
        expect("selection replaced after source exit", lambda f:
               text_at(f, 112, 221, "125", 2, mint, TERM) and pixel(f, 148, 237) == mint,
               "Desktop reaped calculator")
        keys("alt-tab ctrl-v")
        expect("pasted into Counter", lambda f: digit(f, "5"))
        keys("spc spc ctrl-c alt-tab ctrl-a ctrl-v")
        expect("Counter to Terminal", lambda f:
               text_at(f, 112, 221, "7", 2, mint, TERM) and pixel(f, 124, 237) == mint)
        keys("ctrl-c f9 n i h a o spc spc f9 home shift-end")
        expect("wide selection", lambda f: han_at(f, 112, 221, "你好", mint, selected))
        keys("ctrl-insert alt-tab shift-insert")
        expect("Counter rejects text", lambda f: digit(f, "7") and
               text_at(f, 756, 314, "Us", 2, 0xB64428, PAPER))
        keys("alt-tab ctrl-c ctrl-shift-v")
        expect("wide clipboard round trip", lambda f: han_at(f, 112, 221, "你好", mint))
        # Grow to 95 ASCII bytes, then split the first Han scalar at byte 96.
        keys("ctrl-c " + "a " * 19 + "ctrl-shift-c " + "ctrl-v " * 4 +
             "f9 n i h a o spc spc f9 ctrl-shift-c f1 down down down ret")
        expect("Files ready", lambda f: pixel(f, 203, 291) == 0x16364A)
        keys("f ctrl-v")
        expect("UTF-8 split across records in Files", lambda f:
               han_at(f, 692, 385, "你好", 0x142E40, 0xFFFFFF))
        keys("ret")
        expect("file created by explicit Enter", lambda f:
               text_at(f, 367, 290, "aaa", 2, 0x142E40, 0xD8F2EB))
        keys("ctrl-c f 1 ctrl-c ctrl-v")
        expect("clearing name preserves plain Ctrl+C path", lambda f:
               han_at(f, 692, 385, "你好", 0x142E40, 0xFFFFFF))
        keys("esc ctrl-shift-c alt-f4 ctrl-c e c h o spc ctrl-v")
        expect("full path from Files, no implicit Enter", lambda f:
               han_at(f, 580, 221, "你好", mint), "Desktop reaped browse")
        keys("home")
        expect("absolute path prefix", lambda f: text_at(f, 172, 221, "/data/aaa", 2, mint, TERM))
        keys("end spc shift-backslash spc w c spc minus c ret")
        expect("shell counted 108 bytes including newline", lambda f: prompt(f, 7)
               and text_at(f, 64, 281, "108", 2, white, TERM))
        keys("ctrl-shift-delete ctrl-v 1")
        expect("cleared clipboard", lambda f: text_at(f, 112, 301, "1", 2, mint, TERM)
               and pixel(f, 124, 317) == mint)
        keys("ctrl-v ctrl-a")
        expect("empty clipboard does not insert", lambda f:
               text_at(f, 112, 301, "1", 2, mint, selected))
        try:
            send("screendump desktop-clipboard.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")

        # Select physical cells in shell output. Soft wraps have no separator,
        # hard breaks must become a single space and never an Enter.
        def drag_text(x1, y1, x2, y2):
            move(x1, y1)
            send("mouse_button 1")
            move(x2, y2)
            send("mouse_button 0")
            move(608, 450)

        def right_menu(x0, y0, item):
            move(x0, y0)
            monitor.button("right", True)
            monitor.button("right", False)
            expect("Terminal context menu", lambda f:
                   text_at(f, x0 + 16, y0 + 49, "Paste", 2, 0x102B40, 0xF3F8F9))
            move(x0 + 164, y0 + 22 + item * 34)
            click()
            move(608, 450)

        keys("esc e c h o spc f9 n i h a o spc spc f9 1 2 3 ret")
        expect("mixed output before mouse copy", lambda f: prompt(f, 9)
               and han_at(f, 64, 321, "你好", white) and text_at(f, 112, 321, "123", 2, white, TERM))
        drag_text(131, 328, 71, 328)
        expect("reverse drag selected entire wide glyphs", lambda f:
               han_at(f, 64, 321, "你好", white, selected)
               and text_at(f, 112, 321, "12", 2, white, selected)
               and text_at(f, 136, 321, "3", 2, white, TERM))
        try:
            send("screendump desktop-selection.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        right_menu(91, 328, 0)
        right_menu(175, 348, 1)
        expect("right-click paste leaves the command editable", lambda f:
               han_at(f, 112, 341, "你好", mint) and text_at(f, 160, 341, "12", 2, mint, TERM)
               and pixel(f, 184, 357) == mint)
        drag_text(113, 348, 156, 348)
        expect("mouse selection in editable line", lambda f: han_at(f, 112, 341, "你好", mint, selected))
        keys("3")
        expect("typed text replaced only selected clusters", lambda f:
               text_at(f, 112, 341, "312", 2, mint, TERM) and pixel(f, 124, 357) == mint)
        move(136, 348)
        click()
        move(600, 440)
        keys("0")
        expect("click positioned insertion caret", lambda f: text_at(f, 112, 341, "3102", 2, mint, TERM))
        keys("shift-f10 a")
        expect("Shift+F10 then A selected the whole edit", lambda f:
               text_at(f, 112, 341, "3102", 2, mint, selected))
        keys("ctrl-c ctrl-v")
        expect("Ctrl+C copied the selection", lambda f:
               text_at(f, 112, 341, "31023102", 2, mint, TERM))
        keys("ctrl-c ctrl-v")
        expect("Ctrl+C without a selection preserved the clipboard", lambda f:
               text_at(f, 112, 341, "3102", 2, mint, TERM) and pixel(f, 160, 357) == mint)
        keys("esc e c h o spc a b ret e c h o spc c d ret")
        expect("multiple output lines", lambda f: prompt(f, 13)
               and text_at(f, 64, 361, "ab", 2, white, TERM) and text_at(f, 64, 401, "cd", 2, white, TERM))
        drag_text(65, 367, 88, 408)
        expect("cross-line transcript selection", lambda f:
               text_at(f, 64, 361, "ab", 2, white, selected)
               and text_at(f, 64, 401, "cd", 2, white, selected))
        keys("ctrl-c ctrl-v")
        expect("line breaks flattened without execution", lambda f:
               text_at(f, 112, 421, "ab / $ echo cd cd", 2, mint, TERM)
               and pixel(f, 316, 437) == mint)
        keys("esc e c h o spc " + "x " * 46 + "a b c d ret")
        expect("output wrapped after ab", lambda f:
               prompt(f, 16) and text_at(f, 616, 441, "ab", 2, white, TERM)
               and text_at(f, 64, 461, "cd", 2, white, TERM))
        drag_text(617, 447, 88, 468)
        keys("ctrl-c ctrl-v")
        expect("soft wraps copied without spaces", lambda f:
               text_at(f, 112, 481, "abcd", 2, mint, TERM) and pixel(f, 160, 497) == mint)
        keys("esc e c h o spc e ctrl-shift-u 3 0 1 ret ret")
        expect("decomposed input reached the shell", lambda f: prompt(f, 16)
               and text_at(f, 64, 461, "é", 2, white, TERM))
        drag_text(64, 469, 76, 469)
        keys("ctrl-c e c h o spc ctrl-v spc shift-backslash spc w c spc minus c ret")
        expect("mouse copy preserved the original combining sequence", lambda f:
               prompt(f, 16) and text_at(f, 64, 461, "4", 2, white, TERM))
        keys("pgup")
        expect("oldest output in scrollback", lambda f: text_at(f, 64, 161, "SceneOS", 2, mint, TERM))
        drag_text(65, 168, 147, 168)
        expect("selection in scrollback", lambda f: text_at(f, 64, 161, "SceneOS", 2, mint, selected))
        keys("ctrl-c ctrl-v")
        expect("copied history into the live edit", lambda f: text_at(f, 112, 481, "SceneOS", 2, mint, TERM))

        keys("spc t e s t")
        move(223, 488)
        click()
        click()
        move(560, 412)
        expect("double-click selected a word", lambda f:
               text_at(f, 112, 481, "SceneOS ", 2, mint, TERM)
               and text_at(f, 208, 481, "test", 2, mint, selected))
        move(154, 488)
        click()
        click()
        click()
        move(564, 420)
        expect("triple-click selected the edit line", lambda f:
               text_at(f, 112, 481, "SceneOS test", 2, mint, selected))
        move(113, 488)
        send("mouse_button 1")
        move(330, 490)
        keys("esc")
        send("mouse_button 0")
        expect("Esc cancelled selection without clearing the draft", lambda f:
               text_at(f, 112, 481, "SceneOS test", 2, mint, TERM))
        move(113, 488)
        send("mouse_button 1")
        move(792, 441)
        move(824, 490)
        send("mouse_button 0")
        expect("selection captured outside the Terminal without clicking Counter", lambda f:
               text_at(f, 112, 481, "SceneOS test", 2, mint, selected) and digit(f, "7"))

    def file_checks():
        ink, paper, selected = 0x142E40, 0xF8FAFB, 0xD8F2EB
        warn, teal = 0xAE3C20, 0x136A68

        def row(f, i, name, bg=selected):
            return text_at(f, 367, 290 + i * 37, name, 2, ink, bg)

        def status(f, name, color=teal):
            return text_at(f, 332, 517, name, 2, color, paper)

        def at(x, y):
            move(202 + x, 187 + y)
            click()

        def launch():
            keys("f1 down down down ret")

        keys("e c h o spc 1 0 spc shift-dot spc slash d a t a slash 1 ret")
        expect("shell created source", lambda f: prompt(f, 4))
        launch()
        expect("Files showing the live volume", lambda f: row(f, 0, "1"))

        def small(f, x, y, text, ink, bg):
            for i, char in enumerate(text):
                for j, expected in enumerate(outline_check.scanlines(char, 10, 14, ink, bg)):
                    start = ((y + j) * 1024 + x + i * 10) * 3
                    if f[start:start + len(expected)] != expected:
                        return False
            return True

        expect("readable size and hint", lambda f:
               small(f, 768, 291, "3 B", 0x496374, selected) and
               small(f, 332, 539, "Ctrl+L", 0x496374, paper))

        def address(f, path):
            return text_at(f, 344, 204, path, 2, ink, 0xFFFFFF)

        def right_click(x, y):
            move(x, y)
            monitor.button("right", True)
            monitor.button("right", False)

        def menu_item(f, x, y, i, text, *, selected=False, disabled=False):
            return text_at(f, x + 16, y + 15 + i * 34, text, 2, 0x829399 if disabled else 0x102B40,
                           0xD1E8EF if selected else 0xF3F8F9)

        def double_click(i):
            move(457, 294 + i * 37)
            click()
            click()

        def field(f, value, highlighted=False, x=356):
            return text_at(f, x, 203, value, 2, 0xFFFFFF if highlighted else ink,
                           0x275573 if highlighted else 0xFFFFFF)

        keys("tab")
        expect("Tab skips disabled history", lambda f: pixel(f, 305, 220) == teal)
        keys("ctrl-l")
        expect("Ctrl+L selects the address", lambda f: field(f, "/data", True))
        keys("ctrl-c slash b i n ret")
        expect("address opened /bin", lambda f: address(f, "/bin") and row(f, 0, "abi"))
        keys("alt-d ctrl-v")
        expect("pasting the copied address waits for Enter", lambda f:
               field(f, "/data") and row(f, 0, "abi"))
        keys("ret")
        expect("address returned to data", lambda f: address(f, "/data") and row(f, 0, "1"))
        at(246, 24)
        expect("click selects address", lambda f: field(f, "/data", True))
        keys("slash n o n e ret")
        expect("invalid address stays editable", lambda f: field(f, "/none") and row(f, 0, "1"))
        keys("ctrl-a 1 ret")
        expect("relative address previews file", lambda f: text_at(f, 224, 273, "10", 2, ink, paper))
        keys("esc ctrl-l end slash 1 ret")
        expect("absolute file address", lambda f: text_at(f, 224, 273, "10", 2, ink, paper))
        keys("esc ctrl-l slash b i n ret ctrl-l slash d a t a slash 1 ret")
        expect("file address navigates from a different directory", lambda f:
               text_at(f, 224, 273, "10", 2, ink, paper))
        keys("esc alt-d")
        expect("Alt+D selects directory", lambda f: field(f, "/data", True))
        move(370, 210)
        send("mouse_button 1")
        move(418, 210)
        send("mouse_button 0")
        move(668, 222)
        expect("drag selected part of address", lambda f:
               field(f, "/") and field(f, "data", True, 368))
        try:
            send("screendump desktop-address.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("ctrl-c b i n")
        expect("replace selected text only", lambda f: field(f, "/bin"))
        keys("esc f ctrl-v")
        expect("pasted logical selection into name", lambda f:
               text_at(f, 260, 385, "data", 2, ink, 0xFFFFFF))
        keys("home shift-right shift-right")
        expect("Shift extends an edit selection", lambda f:
               text_at(f, 260, 385, "da", 2, 0xFFFFFF, 0x275573) and
               text_at(f, 284, 385, "ta", 2, ink, 0xFFFFFF))
        keys("delete")
        expect("delete replaces just the selection", lambda f:
               text_at(f, 260, 385, "ta", 2, ink, 0xFFFFFF))
        right_click(487, 390)
        expect("name field context menu", lambda f: menu_item(f, 487, 390, 2, "Select all"))
        keys("a")
        expect("context selected name", lambda f: text_at(f, 260, 385, "ta", 2, 0xFFFFFF, 0x275573))
        keys("esc")
        expect("list ready for folder menu", lambda f: row(f, 0, "1"))
        right_click(457, 402)
        expect("empty space menu disables non-file paste", lambda f:
               menu_item(f, 457, 402, 0, "New folder", selected=True)
               and menu_item(f, 457, 402, 1, "Paste", disabled=True))
        keys("n")
        expect("context New folder", lambda f: text_at(f, 226, 204, "New folder", 2, 0xFFFFFF, 0x16364A))
        keys("esc f x dot t x t ret end f2")
        expect("F2 keeps extension outside selection", lambda f:
               text_at(f, 260, 385, "X", 2, 0xFFFFFF, 0x275573) and
               text_at(f, 272, 385, ".TXT", 2, ink, 0xFFFFFF))
        keys("d o c ret")
        expect("renamed file retained extension", lambda f: row(f, 1, "DOC.TXT"))
        keys("home")
        expect("selected first row", lambda f: row(f, 0, "1"))
        right_click(493, 332)
        expect("right-click targets the second row", lambda f:
               row(f, 1, "DOC.TXT") and menu_item(f, 493, 332, 0, "Open", selected=True)
               and menu_item(f, 493, 332, 3, "Delete"))
        move(609, 422)
        expect("Rename hover", lambda f: menu_item(f, 493, 332, 2, "Rename", selected=True))
        try:
            send("screendump desktop-file-menu.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        send("mouse_button 1")
        move(617, 456)
        send("mouse_button 0")
        expect("release on Delete cannot invoke Rename or Delete", lambda f:
               row(f, 1, "DOC.TXT") and menu_item(f, 493, 332, 3, "Delete", selected=True))
        keys("esc shift-f10")
        expect("keyboard context next to selection", lambda f: menu_item(f, 328, 335, 4, "Properties"))
        keys("f2")
        expect("context F2 started a stem rename", lambda f:
               text_at(f, 260, 385, "DOC", 2, 0xFFFFFF, 0x275573))
        keys("esc")
        expect("menu command cancelled", lambda f: row(f, 1, "DOC.TXT"))
        keys("shift-f10 alt-ret")
        expect("context shows selected file properties", lambda f:
               text_at(f, 224, 273, "DOC.TXT", 2, ink, paper))
        keys("esc")
        right_click(493, 332)
        move(614, 454)
        click()
        expect("context Delete requires confirmation", lambda f:
               text_at(f, 224, 249, "DOC.TXT", 2, ink, paper))
        keys("y home")
        expect("temporary text file removed", lambda f: row(f, 0, "1") and pixel(f, 334, 330) == paper)
        move(778, 251)
        expect("hover Delete", lambda f: pixel(f, 746, 240) == 0x318782)
        send("mouse_button 1")
        expect("press Delete without opening a prompt", lambda f:
               row(f, 0, "1") and pixel(f, 746, 240) == 0x075953)
        move(711, 251)
        send("mouse_button 0")
        expect("release over Move cancels both", lambda f:
               row(f, 0, "1") and pixel(f, 746, 240) == 0xFFE7DF)
        keys("tab")
        expect("Tab starts at Back when available", lambda f: pixel(f, 224, 220) == teal)
        keys("shift-tab shift-tab spc")
        expect("reverse Tab to Info", lambda f: text_at(f, 224, 245, "File", 2, teal, paper))
        keys("esc alt-ret")
        expect("Alt+Enter properties", lambda f: text_at(f, 224, 273, "1", 2, ink, paper))
        keys("alt-left ctrl-shift-n")
        expect("Ctrl+Shift+N new folder", lambda f: text_at(f, 226, 204, "New folder", 2,
               0xFFFFFF, 0x16364A))
        keys("alt-ret")
        expect("Alt+Enter does not submit a name", lambda f: pixel(f, 260, 403) == 0x007D76)
        keys("esc alt-up")
        expect("Alt+Up to root", lambda f: address(f, "/ ") and row(f, 0, "bin"))
        keys("alt-left")
        expect("Alt+Left back", lambda f: address(f, "/data") and row(f, 0, "1"))
        keys("alt-right")
        expect("Alt+Right forward", lambda f: address(f, "/ ") and row(f, 0, "bin"))
        at(26, 24)
        expect("Back arrow", lambda f: address(f, "/data") and row(f, 0, "1"))
        at(65, 24)
        expect("Forward arrow", lambda f: address(f, "/ ") and row(f, 0, "bin"))
        if "PS/2 mouse protocol: Explorer" in check("mouse protocol"):
            monitor.button("side", True)
            monitor.button("side", False)
            expect("mouse Back", lambda f: address(f, "/data"))
            monitor.button("extra", True)
            monitor.button("extra", False)
            expect("mouse Forward", lambda f: address(f, "/ ") and row(f, 0, "bin"))
        keys("alt-left")
        expect("returned to file", lambda f: row(f, 0, "1"))
        double_click(0)
        expect("double-click read 10", lambda f: text_at(f, 224, 273, "10", 2, ink, paper))
        keys("esc ret")
        expect("text preview read 10", lambda f: text_at(f, 224, 273, "10", 2, ink, paper))
        keys("esc delete ret")
        expect("Enter alone cannot delete", lambda f: text_at(f, 224, 249, "1", 2, ink, paper))
        keys("shift-tab ret")
        expect("Enter cannot delete even with the button focused", lambda f:
               text_at(f, 224, 249, "1", 2, ink, paper))
        keys("alt-tab")
        expect("Terminal active during confirmation", lambda f: prompt(f, 4)
               and pixel(f, 270, 217) == TERM)
        keys("e c h o spc 5 spc shift-dot spc slash d a t a slash 1 ret")
        expect("Terminal replaced contents", lambda f: prompt(f, 5))
        keys("alt-tab y")
        expect("stale deletion refused", lambda f: status(f, "Files", warn))
        keys("f5 ret")
        expect("replacement survived", lambda f: text_at(f, 224, 273, "5", 2, ink, paper))
        keys("esc")
        at(220, 64)
        expect("new folder dialog", lambda f: pixel(f, 260, 403) == 0x007D76)
        keys("h e l l o ret")
        expect("folder created", lambda f: row(f, 1, "HELLO", 0xFFFFFF))
        right_click(493, 295)
        keys("c")
        double_click(1)
        expect("folder double-click", lambda f: address(f, "/data/HELLO"))
        right_click(504, 389)
        expect("copied file enables folder Paste", lambda f: menu_item(f, 504, 389, 1, "Paste"))
        keys("v")
        expect("context Paste still requires review", lambda f:
               text_at(f, 296, 296, "/data/HELLO/1", 2, ink, paper))
        keys("esc")
        keys("alt-right")
        expect("new navigation discarded old forward history", lambda f:
               address(f, "/data/HELLO") and pixel(f, 268, 210) == 0x93AEBC)
        keys("alt-left")
        expect("back restores selected row", lambda f: row(f, 1, "HELLO"))
        try:
            send("screendump desktop-navigation.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("ctrl-shift-n z ret end ret")
        expect("new folder opened", lambda f: address(f, "/data/Z"))
        keys("alt-left delete y")
        expect("removed directory in history", lambda f: address(f, "/data") and status(f, "Dele"))
        keys("alt-right")
        expect("missing forward destination keeps current listing", lambda f:
               address(f, "/data") and row(f, 1, "HELLO") and pixel(f, 322, 333) == teal)
        keys("home f 0 ret")
        expect("empty file created", lambda f: row(f, 2, "0", 0xFFFFFF))
        at(220, 179)
        expect("clicked empty file", lambda f: row(f, 2, "0"))
        keys("delete esc")
        expect("deletion cancelled", lambda f: row(f, 2, "0"))
        keys("delete y")
        expect("empty file removed", lambda f: row(f, 1, "HELLO") and status(f, "Dele"))
        keys("up c 1 ret")
        expect("copy cannot clobber", lambda f: text_at(f, 242, 453, "alre", 2, warn, paper))
        keys("ctrl-c h e l l o slash 0 ret")
        expect("copy to subdirectory", lambda f: status(f, "Copy"))
        keys("m h e l l o slash 1 ret")
        expect("move to subdirectory", lambda f: row(f, 0, "HELLO") and status(f, "M"))
        keys("delete y")
        expect("nonempty deletion refused", lambda f: status(f, "dire", warn))
        keys("ret")
        expect("opened HELLO", lambda f: row(f, 0, "0") and row(f, 1, "1", 0xFFFFFF))
        keys("f2 backspace f9 n i h a o spc spc f9")
        expect("Pinyin name in editor", lambda f: han_at(f, 260, 385, "你好", ink, 0xFFFFFF))
        keys("left 1 backspace ret")
        expect("renamed using Unicode", lambda f: row(f, 0, "1", 0xFFFFFF) and
               han_at(f, 367, 327, "你好", ink, selected))
        try:
            send("screendump desktop-files.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("ret")
        expect("Unicode copy contains 5", lambda f: text_at(f, 224, 273, "5", 2, ink, paper))
        keys("esc f 0 ret f 2 ret f 3 ret f 4 ret f 7 ret home")
        expect("first page full", lambda f: row(f, 0, "0") and row(f, 5, "4", 0xFFFFFF))
        keys("f2 backspace " + "a " * 52 + "5 ret")
        expect("long rename selected at the end of a full viewport", lambda f:
               row(f, 5, "aaa") and small(f, 302, 533, "7", 0xFFFFFF, 0x16364A) and
               pixel(f, 812, 499) == 0x829EAD)
        keys("i")
        expect("wrapped name in Info", lambda f: text_at(f, 224, 296, "aaaa5", 2, ink, paper))
        keys("esc delete")
        expect("complete name at deletion", lambda f: text_at(f, 224, 269, "aaaa5", 2, ink, paper))
        at(515, 317)
        expect("deleting the last file selects its predecessor", lambda f:
               row(f, 0, "1", 0xFFFFFF) and row(f, 5, "7") and pixel(f, 812, 499) == paper)
        for name in ("7", "4", "3", "2"):
            keys("end")
            expect(f"select {name}", lambda f: row(f, "12347".index(name) + 1, name))
            keys("delete y")
        expect("two entries left", lambda f: han_at(f, 367, 327, "你好", ink, selected)
               and pixel(f, 334, 365) == paper)
        at(57, 177)
        expect("read-only applications", lambda f: row(f, 0, "abi") and row(f, 1, "ai", 0xFFFFFF)
               and row(f, 2, "aid", 0xFFFFFF) and row(f, 3, "bro", 0xFFFFFF)
               and text_at(f, 759, 245, "Del", 2, 0x78909F, 0xE7EEF1))
        at(574, 66)
        expect("disabled Delete cannot arm a confirmation", lambda f:
               row(f, 0, "abi") and pixel(f, 746, 240) == 0xE7EEF1)
        right_click(462, 298)
        expect("read-only Rename and Delete disabled", lambda f:
               menu_item(f, 462, 298, 2, "Rename", disabled=True)
               and menu_item(f, 462, 298, 3, "Delete", disabled=True))
        keys("d")
        expect("disabled command kept menu open", lambda f:
               menu_item(f, 462, 298, 2, "Rename", disabled=True))
        keys("esc")
        right_click(493, 434)
        expect("read-only menu on another row", lambda f:
               menu_item(f, 493, 434, 2, "Rename", disabled=True))
        move(694, 393)
        click()
        expect("outside click dismisses instead of selecting row", lambda f:
               pixel(f, 322, 435) == teal and pixel(f, 534, 475) == 0xFFFFFF)
        keys("home n")
        expect("read-only creation refused", lambda f: status(f, "read", warn))
        keys("right")
        expect("directory next page", lambda f: row(f, 0, "cat") and row(f, 5, "desktop", 0xFFFFFF))
        keys("left")
        expect("back to last row of page one", lambda f: pixel(f, 321, 472) == teal)
        keys("ret")
        expect("ELF hex preview", lambda f: text_at(f, 224, 273, "7F", 2, 0x194A59, paper))
        keys("esc")
        move(429, 336)
        monitor.wheel("down")
        expect("wheel moves the viewport three rows and preserves selection", lambda f:
               row(f, 0, "browse", 0xFFFFFF) and row(f, 2, "calculator") and row(f, 5, "counter", 0xFFFFFF))
        monitor.wheel("down")
        expect("off-screen selection stays attached to calculator", lambda f:
               row(f, 0, "cat", 0xFFFFFF) and status(f, "Selection off screen"))
        keys("shift-f10")
        expect("keyboard menu reveals off-screen row", lambda f:
               pixel(f, 321, 290) == teal and menu_item(f, 328, 280, 0, "Open", selected=True))
        keys("p")
        expect("off-screen command targets original file", lambda f:
               text_at(f, 308, 204, "calculator", 2, 0xFFFFFF, 0x16364A))
        keys("esc home")
        expect("Home returns to first row", lambda f: row(f, 0, "abi"))
        move(812, 292)
        expect("thumb hover", lambda f: pixel(f, 812, 285) == 0x318782)
        send("mouse_button 1")
        move(812, 494)
        expect("drag thumb to the end", lambda f:
               row(f, 5, "wc", 0xFFFFFF) and pixel(f, 810, 485) == teal)
        try:
            send("screendump desktop-scroll.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("esc")
        send("mouse_button 0")
        expect("Esc rolls back thumb drag", lambda f: row(f, 0, "abi") and row(f, 1, "ai", 0xFFFFFF))
        move(813, 291)
        send("mouse_button 1")
        move(812, 493)
        send("mouse_button 0")
        expect("release commits scroll without retargeting", lambda f:
               row(f, 5, "wc", 0xFFFFFF) and status(f, "Selection off screen"))
        keys("down")
        expect("arrow follows original selection", lambda f: row(f, 0, "ai") and row(f, 1, "aid", 0xFFFFFF))
        keys("end")
        expect("End selects last entry across the directory", lambda f: row(f, 5, "wc"))
        keys("home")
        expect("keyboard returns to the beginning", lambda f: row(f, 0, "abi"))
        keys("down down pgdn")
        expect("Page Down preserves the relative row", lambda f: row(f, 2, "counter") and
               row(f, 0, "cat", 0xFFFFFF))
        keys("pgup")
        expect("Page Up preserves the relative row", lambda f: row(f, 2, "aid") and
               row(f, 0, "abi", 0xFFFFFF))
        keys("home")
        move(812, 406)
        click()
        expect("track pages on release without selecting", lambda f:
               row(f, 0, "cat", 0xFFFFFF) and status(f, "Selection off screen"))
        monitor.wheel("up")
        expect("wheel back toward top", lambda f: row(f, 0, "browse", 0xFFFFFF))
        keys("alt-tab e c h o spc 5 spc shift-dot spc slash d a t a slash h e l l o slash 1 ret")
        expect("concurrent write during directory scroll", lambda f: prompt(f, 6))
        keys("alt-tab")
        expect("returned to scrolled directory", lambda f: row(f, 0, "browse", 0xFFFFFF))
        monitor.wheel("down")
        expect("stale scroll leaves rows intact", lambda f:
               row(f, 0, "browse", 0xFFFFFF) and status(f, "Files", warn))
        keys("f5 home")
        expect("explicit refresh resumes scrolling", lambda f: row(f, 0, "abi"))
        move(426, 338)
        expect("hover reports the pointed row", lambda f: pixel(f, 372, 350) == 0x8BC8CC)
        at(56, 219)
        keys("right down down down")
        expect("SDK folder selected", lambda f: row(f, 3, "sdk"))
        keys("ret down")
        expect("SDK include folder", lambda f: row(f, 0, "boo", 0xFFFFFF)
               and row(f, 1, "inc") and row(f, 2, "src", 0xFFFFFF))
        keys("ret down down ret")
        expect("nested SDK headers", lambda f: row(f, 0, "abi") and row(f, 1, "mem", 0xFFFFFF))
        at(56, 219)
        keys("home right right down down")
        expect("width resource selected at clamped last page", lambda f: row(f, 3, "wid"))
        keys("c slash d a t a slash 2 ret")
        expect("binary copy from archive", lambda f: status(f, "Copy"))
        keys("home down down down down down")
        expect("font resource selected", lambda f: row(f, 5, "plan"))
        keys("c slash d a t a slash 3 ret")
        expect("large copy progress", lambda f: pixel(f, 770, 405) == 0xDCDEE6)
        keys("esc")
        expect("large copy cancelled", lambda f: status(f, "Copy", warn))
        keys("alt-f4")
        expect("Files exited", lambda f: prompt(f, 6), "Desktop reaped browse")
        launch()
        expect("reopened volume", lambda f: row(f, 0, "2") and row(f, 1, "HELLO", 0xFFFFFF))
        keys("end")
        expect("last volume entry", lambda f: row(f, 1, "HELLO"))
        keys("home")
        expect("first volume entry", lambda f: row(f, 0, "2"))
        keys("down ret")
        expect("reopened Unicode entry", lambda f: han_at(f, 367, 327, "你好", ink, 0xFFFFFF))
        keys("alt-f4")
        expect("both instances reaped", lambda f: prompt(f, 6)
               and check("reap").count("Desktop reaped browse") == 2)

    def automation_checks():
        def command_line(line):
            mapping = {" ": "spc", "/": "slash", ">": "shift-dot", "C": "shift-c", "-": "minus"}
            keys(" ".join(mapping.get(c, c) for c in line) + " ret")

        def review(f):
            return (pixel(f, 25, 25) == 0x0D2031 and
                    text_at(f, 548, 530, "Allow", 2, 0xFFFFFF, 0x006A62))

        def copy_review(f):
            return (review(f) and text_at(f, 236, 364, "/data/a", 2, 0x142E40, 0xF8FAFB)
                    and text_at(f, 236, 436, "/data/b", 2, 0x142E40, 0xF8FAFB))

        command_line("echo hello >/data/a")
        expect("copy source created", lambda f: prompt(f, 4))
        command_line("ai windows >/data/l")
        expect("desktop status via aid", lambda f: prompt(f, 5))
        command_line("ai copy /data/a /data/b >/data/d")
        expect("full source and destination paths", copy_review)
        keys("ret")
        expect("plain Enter does not approve", copy_review)
        keys("esc")
        expect("denial delivered", lambda f: prompt(f, 6))
        command_line("ai copy /data/a /data/b >/data/c")
        expect("new independent approval", copy_review)
        try:
            send("screendump desktop-review.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        move(654, 540)
        click()
        expect("mouse accepted copy", lambda f: prompt(f, 7))
        keys("f10")
        expect("trusted audit after caller exit", lambda f:
               text_at(f, 236, 341, "approved", 2, 0x006A62, 0xF8FAFB) and
               text_at(f, 236, 465, "/data/b", 2, 0x142E40, 0xF8FAFB))
        keys("up")
        expect("preceding denied request", lambda f:
               text_at(f, 236, 341, "denied", 2, 0x006A62, 0xF8FAFB))
        keys("esc")
        expect("left audit viewer", lambda f: prompt(f, 7))
        command_line("ai copy /data/a /data/b >/data/e")
        expect("overwrite denied before review", lambda f: prompt(f, 8))
        command_line("cat /data/b")
        expect("copied bytes in Terminal", lambda f: prompt(f, 10) and
               text_at(f, 64, 341, "hello", 2, 0xE3EDF0, TERM))
        move(825, 602)
        command_line("ai ask calculator")
        expect("named application awaiting consent", lambda f: review(f) and
               text_at(f, 236, 364, "Calculator", 2, 0x142E40, 0xF8FAFB))
        keys("ctrl-ret")
        expect("trusted launch after keyboard approval", lambda f:
               text_at(f, 630, 240, "0", 3, 0x152E40, 0xEDF2F5))
        keys("2 shift-equal 3 ret")
        expect("launched Calculator accepts input", lambda f:
               text_at(f, 630, 240, "5", 3, 0x152E40, 0xEDF2F5))
        keys("alt-f4")
        expect("approved client reaped", lambda f: pixel(f, 420, 245) == TERM,
               "Desktop reaped calculator")
        command_line("ai --timeout 3 copy /data/a /data/x >/data/t")
        expect("pending approval with a short deadline", lambda f: review(f) and
               text_at(f, 236, 436, "/data/", 2, 0x142E40, 0xF8FAFB))
        expect("expired review dismissed", lambda f: pixel(f, 420, 245) == TERM)
        time.sleep(0.3)
        keys("f10")
        expect("timeout recorded after cancellation", lambda f:
               text_at(f, 392, 341, "timeout", 2, 0x142E40, 0xF8FAFB))
        keys("esc")
        expect("expired request left desktop responsive", lambda f: pixel(f, 420, 245) == TERM)

    def switcher_checks():
        def terminal_front(f):
            # Near Terminal overlaps the far Counter at 714. A painter's
            # algorithm in submission order would show Counter there.
            return (pixel(f, 0, 0) == 0x0B1B30 and pixel(f, 714, 389) == TERM and
                    pixel(f, 862, 389) == PAPER and pixel(f, 872, 310) == 0xD9E5E6 and
                    pixel(f, 872, 285) == 0x1B3B60)

        def counter_front(f):
            return (pixel(f, 0, 0) == 0x0B1B30 and pixel(f, 690, 379) == PAPER and
                    pixel(f, 860, 379) == TERM)

        keys("f6")
        expect("perspective, occlusion and live textures", terminal_front,
               "virtio-gpu: VirGL perspective frame complete")
        try:
            send("screendump desktop-switcher.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("right")
        expect("projected Counter selected", counter_front)
        keys("spc esc")
        expect("cancel kept focus and consumed Space", lambda f: prompt(f, 3) and digit(f, "0"))
        keys("f6")
        expect("reopened projection", terminal_front)
        move(714, 389)
        click()
        expect("nearest plane won overlapping click", lambda f: prompt(f, 3) and digit(f, "0"))
        keys("f6")
        expect("terminal remained selected", lambda f: pixel(f, 710, 391) == TERM and
               pixel(f, 0, 0) == 0x0B1B30)
        move(862, 390)
        click()
        # The pointer covers the bottom right of the 36x48 digit cell.
        # Move it clear before comparing the entire glyph and background.
        move(880, 400)
        keys("spc")
        expect("tilted plane activated live Counter", lambda f: digit(f, "1"))
        move(917, 275)
        click()
        expect("Counter minimized before switch", lambda f: pixel(f, 750, 400) != PAPER)
        keys("f6")
        expect("minimized client retained", terminal_front)
        monitor.wheel("down")
        expect("wheel advanced selection", counter_front)
        keys("ret")
        expect("Enter restored minimized Counter", lambda f: digit(f, "1"))
        move(780, 442)
        click()
        expect("reset after projected selection", lambda f: digit(f, "0"))
        keys("f6 left")
        expect("reverse via arrow", lambda f: pixel(f, 714, 389) == TERM and
               pixel(f, 0, 0) == 0x0B1B30)
        keys("ret")
        expect("selected Terminal accepted", lambda f: prompt(f, 3) and digit(f, "0"))

    def window_checks():
        # Use the ordinary boot. A launch is successful only after the
        # client has drawn its own first frame through IPC.
        def calculator(value):
            return lambda f: text_at(f, 648 - len(value) * 18, 240, value, 3, 0x152E40, 0xEDF2F5)

        def menu_open(f):
            return pixel(f, 26, 654) == 0x102B40 and pixel(f, 338, 674) == 0x102B40

        def active(f, n, i):
            end = 758 if n <= 7 else 878
            width = min(158, (end - 164) // n)
            return pixel(f, 164 + i * width + (width - 10) // 2, 756) == 0x7FE5C4

        monitor.key("meta_l", True)
        time.sleep(0.12)
        expect("Win down waits for a possible chord", lambda f: not menu_open(f) and active(f, 2, 0))
        monitor.key("meta_l", False)
        expect("Win alone opens Start on release", menu_open)
        keys("meta_r")
        expect("right Win closes Start", lambda f: not menu_open(f))
        keys("meta_l-spc")
        layout("INTL")
        keys("meta_l-spc meta_l-spc meta_l-spc")
        layout("US")
        keys("meta_l-q")
        expect("unassigned chord did not type or open Start", lambda f: prompt(f, 3) and not menu_open(f))
        keys("meta_l-tab")
        expect("Win+Tab keeps window picker visible", lambda f: pixel(f, 515, 360) == 0x7FE5C4)
        keys("esc meta_l-2")
        expect("Win+2 switches to Counter", lambda f: active(f, 2, 1) and digit(f, "0"))
        move(897, 442)
        expect("Counter hover highlights only the button", lambda f: pixel(f, 848, 429) == 0x147881)
        send("mouse_button 1")
        expect("held increment waits for release", lambda f:
               digit(f, "0") and pixel(f, 848, 429) == 0x0B4C55)
        move(774, 442)
        send("mouse_button 0")
        expect("release over Reset cancels increment", lambda f:
               digit(f, "0") and pixel(f, 848, 429) == 0xB64428)
        move(897, 442)
        send("mouse_button 1")
        keys("esc")
        send("mouse_button 0")
        move(705, 621)
        expect("Esc cancelled the button without a click", lambda f:
               digit(f, "0") and pixel(f, 848, 429) == 0xB64428)
        keys("shift-tab spc")
        expect("Counter keyboard focus activates +1", lambda f:
               digit(f, "1") and pixel(f, 860, 461) == 0xFFFFFF)
        keys("tab ret")
        expect("Counter keyboard focus activates Reset", lambda f:
               digit(f, "0") and pixel(f, 763, 461) == 0x136A68)
        keys("meta_l-down")
        expect("Win+Down minimizes a fixed window", lambda f: active(f, 2, 0) and not digit(f, "0"))
        keys("meta_l-d")
        expect("Win+D hides visible windows", lambda f: not prompt(f, 3) and not digit(f, "0") and
               not active(f, 2, 0) and not active(f, 2, 1))
        move(1015, 741)
        click()
        expect("desktop strip restores only previously visible windows", lambda f:
               prompt(f, 3) and active(f, 2, 0) and not digit(f, "0"))
        keys("meta_l-2 meta_l-1")
        expect("pinned tasks keep their original order", lambda f: prompt(f, 3) and digit(f, "0")
               and active(f, 2, 0))
        click()
        expect("desktop strip hides both windows", lambda f: not prompt(f, 3) and not digit(f, "0"))
        keys("meta_r-d")
        expect("Win+D restored both and focus", lambda f: prompt(f, 3) and digit(f, "0")
               and active(f, 2, 0))
        keys("meta_l-i")
        expect("Win+I opens Settings", lambda f: active(f, 3, 2) and
               text_at(f, 242, 468, "Sessio", 2, 0x496374, 0xF8FAFB))
        keys("alt-f4")
        expect("close Settings", lambda f: active(f, 2, 0) and prompt(f, 3), "Desktop reaped settings")
        keys("meta_l-e")
        expect("Win+E opens Files", lambda f: active(f, 3, 2) and
               text_at(f, 246, 161, "Files", 2, 0x152E40, 0xF1F7F4))
        keys("alt-f4")
        expect("close Files", lambda f: active(f, 2, 0) and prompt(f, 3), "Desktop reaped browse")
        move(62, 739)
        send("mouse_button 1")
        expect("Start held without opening", lambda f: not menu_open(f) and pixel(f, 39, 728) == 0x116365)
        move(222, 671)
        send("mouse_button 0")
        expect("dragged off Start cancels", lambda f: not menu_open(f) and active(f, 2, 0))
        move(344, 738)
        send("mouse_button 1")
        expect("Counter held without switching", lambda f: active(f, 2, 0) and pixel(f, 376, 725) == 0x116365)
        move(205, 736)
        send("mouse_button 0")
        expect("release over another button cancels", lambda f: active(f, 2, 0) and digit(f, "0"))
        keys("ctrl-esc")
        expect("Ctrl+Esc opens Start", menu_open)
        keys("esc tab")
        expect("Tab stays in Terminal", lambda f: not menu_open(f) and active(f, 2, 0))
        monitor.key("alt", True)
        keys("tab")
        expect("Alt held shows two previews without activating Counter", lambda f:
               active(f, 2, 0) and pixel(f, 515, 360) == 0x7FE5C4 and
               pixel(f, 655, 389) == PAPER and pixel(f, 450, 405) == TERM)
        keys("shift-tab")
        expect("Shift reverses pending selection", lambda f: pixel(f, 299, 360) == 0x7FE5C4)
        keys("tab esc")
        monitor.key("alt", False)
        expect("Esc cancels without changing focus", lambda f:
               pixel(f, 515, 360) == TERM and active(f, 2, 0))
        monitor.key("alt", True)
        keys("tab")
        monitor.key("alt", False)
        expect("Alt release chooses Counter", lambda f: active(f, 2, 1))
        move(955, 274)
        expect("Close hover", lambda f: pixel(f, 946, 273) == 0xD02D42)
        send("mouse_button 1")
        expect("Close held without closing", lambda f: pixel(f, 946, 273) == 0xAD2034 and digit(f, "0"))
        move(917, 275)
        send("mouse_button 0")
        expect("release over Minimize cancels Close", lambda f:
               pixel(f, 904, 273) == 0xC6DFE6 and digit(f, "0") and active(f, 2, 1))
        move(392, 739)
        click()
        expect("active task minimizes", lambda f: active(f, 2, 0) and pixel(f, 750, 400) != PAPER)
        keys("alt-tab")
        expect("Alt+Tab restores a minimized window", lambda f: active(f, 2, 1) and digit(f, "0"))
        click()
        expect("Counter minimized again", lambda f: active(f, 2, 0) and pixel(f, 750, 400) != PAPER)
        click()
        expect("inactive task restores", lambda f: active(f, 2, 1) and digit(f, "0"))
        keys("f7")
        expect("F7 keeps the picker open", lambda f: pixel(f, 515, 360) == 0x7FE5C4)
        move(633, 407)
        click()
        expect("selected Terminal preview by mouse", lambda f: active(f, 2, 0))
        keys("f1")
        expect("keyboard Start", menu_open)
        keys("esc")
        expect("dismissed Start", lambda f: not menu_open(f))
        move(62, 739)
        click()
        expect("mouse Start", menu_open)
        move(187, 527)
        click()
        expect("Calculator registered", calculator("0"))
        keys("tab")
        expect("Tab focuses the first button", lambda f:
               active(f, 3, 2) and pixel(f, 391, 327) == 0x136A68)
        keys("shift-tab")
        expect("Shift+Tab wraps within Calculator", lambda f:
               active(f, 3, 2) and pixel(f, 598, 535) == 0xFFFFFF)
        if virgl:
            # The calculator covers the right half of Terminal. Its left
            # shadow should darken the terminal without hiding it completely.
            expect("transparent corner, shadow and opaque calculator", lambda f:
                   pixel(f, 352, 152) == TERM and pixel(f, 351, 254) == TERM and
                   0x031C34 < pixel(f, 356, 254) < TERM and pixel(f, 420, 245) == 0xEDF2F5)
        move(476, 414)
        expect("Calculator hover", lambda f: pixel(f, 453, 398) == 0xE0F3F0)
        send("mouse_button 1")
        expect("Calculator defers input until release", lambda f:
               calculator("0")(f) and pixel(f, 453, 398) == 0xB7DEDB)
        try:
            send("screendump desktop-controls.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        move(772, 442)
        send("mouse_button 0")
        expect("Calculator release over Counter cancels", lambda f:
               calculator("0")(f) and active(f, 3, 2) and pixel(f, 453, 398) == 0xFFFFFF)
        keys("5 shift-equal 5 ret")
        expect("calculation using keyboard", calculator("10"))
        keys("slash 1 0")
        move(604, 518)
        click()
        expect("calculation using equals button", calculator("1"))
        move(476, 414)
        click()
        expect("number button starts fresh", calculator("5"))
        keys("slash 0 ret")
        expect("division by zero displayed", lambda f: text_at(f, 377, 208, "Check", 2, 0xB64428, 0xEDF2F5))
        keys("backspace 5 ret")
        expect("calculation recovered", calculator("1"))
        keys("f1 down ret")
        expect("new Counter registered", lambda f: digit(f, "0", 32, 32))
        keys("spc")
        expect("second Counter incremented", lambda f: digit(f, "1", 32, 32))
        keys("alt-tab")
        expect("recent Calculator restored", lambda f: calculator("1")(f)
               and pixel(f, 564, 164) == 0xF1F7F4)
        keys("alt-shift-tab")
        expect("reverse to first Counter", lambda f: digit(f, "0") and active(f, 4, 1))
        keys("alt-tab ctrl-alt-tab tab")
        expect("persistent picker over four clients", lambda f:
               active(f, 4, 2) and pixel(f, 515, 360) == 0x7FE5C4)
        try:
            send("screendump desktop-alt-tab.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("ret")
        expect("forward cycle over three clients", lambda f: digit(f, "1", 32, 32) and active(f, 4, 3))
        try:
            send("screendump desktop-windows.png -f png")
        except ValueError as error:
            print(f"Optional preview unavailable: {error}")
        keys("alt-f4")
        expect("closed second Counter", lambda f: digit(f, "0"), "Desktop reaped counter")
        keys("alt-f4")
        expect("closed Calculator", lambda f: pixel(f, 420, 245) == TERM,
               "Desktop reaped calculator")
        keys("f1 ret")
        expect("new Terminal registered", lambda f: pixel(f, 107, 259) == TERM and
               text_at(f, 120, 253, "$", 2, 0xE3EDF0, TERM))
        keys("e x i t ret")
        expect("second shell reaped", lambda f: prompt(f, 3), "Desktop reaped terminal")

        for n in range(3, 9):
            keys("f1 down ret")
            expect(f"window {n} active", lambda f: active(f, n, n - 1) and not menu_open(f))
        keys("f1 ret")
        expect("ninth window rejected", lambda f: menu_open(f) and
               sized_text_at(f, 34, 669, "Window limit. Close a window.", 14, 0xFFB699, 0x102B40))
        keys("esc")
        expect("eight clients retained", lambda f: not menu_open(f) and active(f, 8, 7))
        if endpoint:
            keys("f6")
            expect("eight live previews", lambda f:
                   pixel(f, 0, 0) == 0x0B1B30 and pixel(f, 690, 379) == PAPER and
                   pixel(f, 860, 379) == TERM and pixel(f, 603, 672) == 0xFA8C62 and
                   pixel(f, 975, 382) == PAPER)
            try:
                send("screendump desktop-eight.png -f png")
            except ValueError as error:
                print(f"Optional preview unavailable: {error}")
            gpu_check.reset(monitor, endpoint, firmware=firmware, disconnect=lose_renderer)
            keys("shift-tab")
            if lose_renderer:
                expect("renderer loss canceled selection and retained focus", lambda f:
                       active(f, 8, 7) and pointer(f, x, y), recovery_marker)
                # F6 is now unavailable. Plain Shift+Tab stays in the client.
                keys("f6 shift-tab")
                expect("no spatial picker after loss", lambda f:
                       active(f, 8, 7) and pixel(f, 0, 0) != 0x0B1B30)
                keys("alt-tab")
            else:
                expect("depth and textures replayed after reset", lambda f:
                       pixel(f, 0, 0) == 0x0B1B30 and pixel(f, 860, 379) == PAPER and
                       pixel(f, 579, 672) == 0xFA8C62 and pixel(f, 920, 382) == TERM,
                       recovery_marker)
                keys("ret")
            expect("eight windows survived renderer interruption", lambda f:
                   active(f, 8, 6) and not active(f, 8, 7) and pixel(f, 420, 245) == TERM and
                   pointer(f, x, y), recovery_marker)
            keys("alt-tab")
            expect("cycle back to top counter after recovery", lambda f: active(f, 8, 7))
        for n in range(7, 1, -1):
            keys("alt-f4")
            expect(f"back to {n} clients", lambda f: active(f, n, n - 1)
                   and check("reap").count("Desktop reaped counter") == 9 - n)
        keys("alt-f4")
        expect("last Counter closed", lambda f: active(f, 2, 0) and
               check("reap").count("Desktop reaped counter") == 8)
        keys("alt-f4")
        expect("all clients closed", lambda f: pixel(f, 100, 180) != TERM and
               check("reap").count("Desktop reaped terminal") == 2)
        keys("alt-tab alt-shift-tab 5 ret f1 ret")
        expect("Start reopened Terminal", lambda f: prompt(f, 3))
        keys("e c h o spc 1 0 ret")
        expect("new shell printed 10", lambda f: prompt(f, 5) and
               text_at(f, 64, 241, "10", 2, 0xE3EDF0, TERM))
        keys("meta_l-shift-1")
        expect("Win+Shift+1 launched another shell", lambda f:
               text_at(f, 120, 253, "$", 2, 0xE3EDF0, TERM))
        keys("alt-f4")
        expect("original shell survived the second instance", lambda f: prompt(f, 5)
               and check("reap").count("Desktop reaped terminal") == 3)

    try:
        monitor = Monitor(process, deadline)
        if gpu:
            gpu_check.verify_devices(monitor, firmware)
        if usb:
            while "USB input online" not in check("USB input"):
                time.sleep(0.05)
        if shortcuts:
            shortcut_checks()
            return
        if resize:
            resize_checks()
            return
        if mode:
            mode_checks()
            return
        if settings and reboot:
            settings_checks()
            return
        expect("antialiased Latin, shell prompt, pointer and zero", lambda f: prompt(f, 3)
               and text_at(f, 64, 161, "SceneOS", 2, 0x79E1C2, TERM)
               and pointer(f, x, y) and digit(f, "0"), "Desktop ready")
        if programs:
            return
        if local_display:
            check_local_display(monitor, check)
        if launcher:
            launcher_checks()
            return
        if automation:
            automation_checks()
            return
        if bidi:
            direction_checks()
            return
        if phrases:
            phrase_checks()
            return
        if codepoints:
            codepoint_checks()
            return
        if settings:
            settings_checks()
            return
        if drag_drop:
            drag_checks()
            return
        if clipboard:
            clipboard_checks()
            return
        if file_manager:
            file_checks()
            return
        if windows:
            if virgl:
                switcher_checks()
            window_checks()
            return
        if usb:
            usb_reconnect()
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
        if endpoint:
            gpu_check.reset(monitor, endpoint, firmware=firmware, disconnect=lose_renderer)
            if usb == "tablet":
                monitor.absolute(x - 20, y)
            else:
                monitor.hmp("mouse_move -20 0")
            x -= 20
            expect("preserved shell, counter and pointer after GPU interruption", lambda f:
                   digit(f, "1") and pointer(f, x, y) and not pointer(f, x + 20, y) and
                   text_at(f, 64, 241, "HELLO", 2, 0xE3EDF0, TERM), recovery_marker)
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
        keys("alt-tab e x i t ret")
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
               and pixel(f, 184, 277) == 0x79E1C2)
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
        layout("AR")
        keys("f8")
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
               han_at(f, 172, 341, "你好", 0x79E1C2) and pixel(f, 220, 357) == 0x79E1C2)
        keys("left backspace end")
        expect("wide character editing", lambda f:
               han_at(f, 172, 341, "好", 0x79E1C2) and pixel(f, 196, 357) == 0x79E1C2)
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
        keys("alt-tab alt-tab h a o")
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
        if endpoint:
            endpoint.close()
        if process.poll() is None:
            process.kill()
        process.wait()
        process.stdin.close()
