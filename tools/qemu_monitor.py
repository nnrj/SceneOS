"""Bounded QMP requests over a disposable test VM's private stdio pipes."""

from __future__ import annotations

import base64
import json
from queue import Empty, Queue
from threading import Thread
import time


class Monitor:
    def __init__(self, process, deadline):
        self.process = process
        self.deadline = deadline
        self.lines = Queue()
        self.serial = 0
        self.reader = Thread(target=self._read, daemon=True)
        self.reader.start()
        if "QMP" not in self._next():
            raise ValueError("QEMU did not send a QMP greeting")
        self._request("qmp_capabilities", {})

    def _read(self):
        try:
            for line in self.process.stdout:
                self.lines.put(line)
        finally:
            self.lines.put(None)

    def _next(self):
        remaining = self.deadline - time.monotonic()
        if remaining <= 0:
            raise ValueError("QMP deadline exceeded")
        try:
            line = self.lines.get(timeout=remaining)
        except Empty as exc:
            raise ValueError("QMP request timed out") from exc
        if line is None:
            raise ValueError("QEMU closed QMP")
        return json.loads(line)

    def _request(self, name, arguments):
        self.serial += 1
        message = {"execute": name, "arguments": arguments, "id": self.serial}
        self.process.stdin.write(json.dumps(message) + "\n")
        self.process.stdin.flush()
        while True:
            reply = self._next()
            if "event" in reply:
                continue
            if reply.get("id") != self.serial or "return" not in reply:
                raise ValueError(f"QMP {name} failed: {reply}")
            return reply["return"]

    def quit(self):
        self._request("quit", {})

    def query_pci(self):
        return self._request("query-pci", {})

    def add_windows_display(self, channel):
        """Pass a single private connection directly to our QEMU process."""
        info = base64.b64encode(channel.share(self.process.pid)).decode("ascii")
        self._request("get-win32-socket", {"info": info, "fdname": "scene"})
        self._request("add_client", {"protocol": "vnc", "fdname": "scene"})

    def stop(self):
        self._request("stop", {})

    def resume(self):
        self._request("cont", {})

    def hmp(self, line):
        result = self._request("human-monitor-command", {"command-line": line.strip()})
        if result.strip():
            raise ValueError(f"QEMU monitor rejected {line.strip()}: {result.strip()}")

    def key(self, name, down):
        self._request("input-send-event", {"events": [
            {"type": "key", "data": {"key": {"type": "qcode", "data": name}, "down": down}}
        ]})

    def remove_device(self, name):
        self._request("device_del", {"id": name})

    def add_usb(self, name, kind, port):
        self._request("device_add", {"driver": "usb-" + kind, "bus": "xhci.0",
                                     "id": name, "port": str(port)})

    def absolute(self, x, y, width=1024, height=768):
        self._request("input-send-event", {"events": [
            {"type": "abs", "data": {"axis": "x", "value": round(x * 32767 / (width - 1))}},
            {"type": "abs", "data": {"axis": "y", "value": round(y * 32767 / (height - 1))}}
        ]})

    def button(self, name, down):
        self._request("input-send-event", {"events": [
            {"type": "btn", "data": {"button": name, "down": down}}
        ]})

    def wheel(self, direction):
        self.button("wheel-" + direction, True)
        self.button("wheel-" + direction, False)
