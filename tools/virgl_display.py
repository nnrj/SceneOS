"""Local Windows viewer for a QEMU EGL display. No listening VNC service."""

from __future__ import annotations

from contextlib import contextmanager
import os
from queue import Empty, Full, Queue
import socket
import struct
import subprocess
from threading import Event, Thread
import time

if __package__:
    from .qemu_monitor import Monitor
else:
    from qemu_monitor import Monitor


def environment():
    # The default D3D11 backend of the Windows ANGLE build can lose
    # renderer fences. Limit this selection to our emulator process.
    if os.name == "nt":
        return {**os.environ, "ANGLE_DEFAULT_PLATFORM": "gl"}
    return None


def smoke_backend():
    # A Linux builder without /dev/dri can use Mesa via GLX under Xvfb.
    if os.name != "nt" and os.environ.get("SCENEOS_VIRGL_DISPLAY") == "sdl":
        return "sdl,gl=on"
    return "egl-headless,gl=on"


class Display:
    """RFB 3.8, true color, raw rectangles and DesktopSize (RFC 6143)."""

    def __init__(self, channel):
        self.channel = channel
        self.width = self.height = self.buttons = 0
        self.keys = {}
        self.frames = Queue(maxsize=2)
        self.stopped = Event()
        self.reader = Thread(target=self.receive, daemon=True)

    def publish(self, item):
        while not self.stopped.is_set():
            try:
                self.frames.put(item, timeout=0.1)
                return
            except Full:
                pass

    def close(self):
        self.stopped.set()
        try:
            self.channel.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        if self.reader.is_alive():
            self.reader.join(timeout=1)

    def next_frame(self, timeout=0):
        item = self.frames.get(timeout=timeout)
        if isinstance(item, Exception):
            raise item
        if len(item) == 2:
            self.width, self.height = item
            self.pointer(self.width // 2, self.height // 2, 0)
        return item

    def send(self, fmt, *values):
        self.channel.sendall(struct.pack(">" + fmt, *values))

    def key(self, code, sym, down):
        if down:
            if not sym or sym > 0xffff:
                return
            self.keys.setdefault(code, sym)
            sym = self.keys[code]
        else:
            sym = self.keys.pop(code, None)
            if sym is None:
                return
        self.send("BB2xI", 4, down, sym)

    def pointer(self, x, y, buttons):
        if self.width:
            self.x = min(max(x, 0), self.width - 1)
            self.y = min(max(y, 0), self.height - 1)
            self.buttons = buttons
            self.send("BBHH", 5, buttons, self.x, self.y)

    def release(self):
        for code in list(self.keys):
            self.key(code, 0, False)
        if self.buttons:
            self.pointer(self.x, self.y, 0)

    def receive(self):
        try:
            with self.channel.makefile("rb") as stream:
                def read(n):
                    data = stream.read(n)
                    if len(data) != n:
                        raise ValueError("QEMU closed the display channel")
                    return data

                if read(12) != b"RFB 003.008\n":
                    raise ValueError("expected QEMU RFB 3.8")
                self.channel.sendall(b"RFB 003.008\n")
                if 1 not in read(read(1)[0]):
                    raise ValueError("unexpected security mode on the private display channel")
                self.send("B", 1)
                if read(4) != bytes(4):
                    raise ValueError("private QEMU display refused the client")
                self.send("B", 1)
                width, height, name = struct.unpack(">HH16xI", read(24))
                if name > 4096:
                    raise ValueError("invalid QEMU display name")
                read(name)
                self.send("B3xBBBBHHHBBB3x", 0, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0)
                self.send("BBHii", 2, 0, 2, 0, -223)
                self.updates(width, height, read)
        except (OSError, ValueError) as exc:
            self.publish(exc)

    def updates(self, width, height, read):
        full = True
        while not self.stopped.is_set():
            if full:
                if not (0 < width <= 4096 and 0 < height <= 4096):
                    raise ValueError("invalid QEMU display size")
                self.publish((width, height))
            self.send("BBHHHH", 3, not full, 0, 0, width, height)
            full = False
            kind = read(1)[0]
            while kind in (2, 3):  # Ignore bell and clipboard, never access host clipboard.
                if kind == 3:
                    size, = struct.unpack(">3xI", read(7))
                    if size > 1024 * 1024:
                        raise ValueError("oversize clipboard message")
                    read(size)
                kind = read(1)[0]
            if kind != 0:
                raise ValueError(f"unexpected QEMU display message {kind}")
            count, = struct.unpack(">xH", read(3))
            for i in range(count):
                x, y, w, h, encoding = struct.unpack(">HHHHi", read(12))
                if encoding == -223 and i == count - 1:
                    width, height = w, h
                    full = True
                    break
                if encoding or not w or not h or x + w > width or y + h > height:
                    raise ValueError("invalid QEMU display rectangle")
                raw = read(w * h * 4)
                rgb = bytearray(w * h * 3)
                rgb[0::3], rgb[1::3], rgb[2::3] = raw[2::4], raw[1::4], raw[0::4]
                self.publish((x, y, f"P6\n{w} {h}\n255\n".encode() + rgb))


@contextmanager
def connection(monitor):
    channel, peer = socket.socketpair()
    with channel, peer:
        monitor.add_windows_display(peer)
        peer.close()
        display = Display(channel)
        display.reader.start()
        try:
            yield display
        finally:
            display.close()


def window(root, tk, display, vm):
    root.title("SceneOS · VirGL")
    root.resizable(False, False)
    image = tk.PhotoImage(master=root, width=1024, height=768)
    label = tk.Label(root, image=image, borderwidth=0, highlightthickness=0,
                     cursor="none", background="#0c1a29")
    label.pack()

    def wheel(event):
        buttons = display.buttons
        display.pointer(event.x, event.y, buttons | (8 if event.delta > 0 else 16))
        display.pointer(event.x, event.y, buttons)

    def button(event, down):
        mask = 1 << (event.num - 1)
        display.pointer(event.x, event.y, display.buttons | mask if down else display.buttons & ~mask)

    label.bind("<Motion>", lambda e: display.pointer(e.x, e.y, display.buttons))
    for i in (1, 2, 3):
        label.bind(f"<ButtonPress-{i}>", lambda e: button(e, True))
        label.bind(f"<ButtonRelease-{i}>", lambda e: button(e, False))
    root.bind("<MouseWheel>", wheel)
    root.bind("<KeyPress>", lambda e: display.key(e.keycode, e.keysym_num, True))
    root.bind("<KeyRelease>", lambda e: display.key(e.keycode, e.keysym_num, False))
    root.bind("<FocusOut>", lambda e: display.release())
    root.protocol("WM_DELETE_WINDOW", root.quit)
    errors = []

    def error(kind, value, traceback):
        errors.append(value)
        root.quit()

    def refresh():
        if vm.poll() is not None:
            raise ValueError(f"QEMU exited with status {vm.returncode}")
        try:
            for _ in range(32):
                item = display.next_frame()
                if len(item) == 2:
                    image.configure(width=display.width, height=display.height)
                else:
                    x, y, ppm = item
                    root.tk.call(str(image), "put", ppm, "-format", "ppm", "-to", x, y)
        except Empty:
            pass
        root.after(8, refresh)

    root.report_callback_exception = error
    root.after(0, refresh)
    root.mainloop()
    if errors:
        raise ValueError(f"SceneOS display failed: {errors[0]}")


def run(command):
    try:
        import tkinter as tk
    except ImportError as exc:
        raise ValueError("Windows --virgl needs Python with Tk support") from exc
    root = tk.Tk()
    try:
        args = [*command, "-display", "egl-headless,gl=on", "-vnc", "none", "-qmp", "stdio"]
        with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              env=environment(), text=True) as vm:
            monitor = None
            try:
                monitor = Monitor(vm, time.monotonic() + 20)
                with connection(monitor) as display:
                    window(root, tk, display, vm)
            finally:
                if monitor and vm.poll() is None:
                    try:
                        monitor.deadline = time.monotonic() + 3
                        monitor.quit()
                        vm.wait(timeout=4)
                    except (OSError, ValueError, subprocess.TimeoutExpired):
                        pass
                if vm.poll() is None:
                    vm.kill()
    finally:
        root.destroy()
