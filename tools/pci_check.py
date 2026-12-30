"""Cross-check the kernel's PCI inventory with a separate QMP device walk."""

import re
from pathlib import Path
import subprocess
import time

if __package__:
    from .qemu_monitor import Monitor
else:
    from qemu_monitor import Monitor


def devices() -> list[str]:
    args = ["-nic", "none"]
    for device in (
        "pcie-root-port,id=port1,slot=9,chassis=9,addr=9.0,multifunction=on",
        "pcie-root-port,id=port2,slot=10,chassis=10,addr=9.1",
        "qemu-xhci,id=usb,bus=port1,addr=0.0",
        "usb-kbd,bus=usb.0,port=1,usb_version=1",
        "virtio-rng-pci,disable-legacy=on,id=rng,bus=port2,addr=0.0",
        "pci-testdev,membar=16M,id=wide,addr=a.0",
    ):
        args.extend(["-device", device])
    # Force allocation of a second inventory page and exercise functions 1..7.
    for slot in (11, 12, 13):
        for function in range(8):
            args.extend(["-device", f"pci-testdev,addr={slot:x}.{function},multifunction=on"])
    return args


def compare(log: str, buses: list[dict]) -> None:
    found = {}
    bars = {}
    for line in log.splitlines():
        if line.startswith("BDF "):
            _, addr, ids, code, header, bridge = line.split()
            if addr in found:
                raise ValueError(f"duplicate PCI function {addr}")
            found[addr] = ids, code, int(header, 16), bridge
        if line.startswith("BAR "):
            _, addr, index, kind, value = line.split()
            key = addr, int(index)
            if key in bars:
                raise ValueError(f"duplicate BAR {key}")
            bars[key] = kind, int(value, 16)
    seen = set()
    checked = set()
    high = False

    def visit(device):
        nonlocal high
        addr = f"0000:{device['bus']:02x}:{device['slot']:02x}.{device['function']}"
        if addr in seen or addr not in found:
            raise ValueError(f"unexpected or missing QMP function {addr}")
        seen.add(addr)
        ids, code, header, numbers = found[addr]
        identity = device["id"]
        if (ids != f"{identity['vendor']:04x}:{identity['device']:04x}" or
                int(code[:4], 16) != device["class_info"]["class"]):
            raise ValueError(f"PCI identity mismatch {addr}: {found[addr]} vs {device}")
        if addr == "0000:00:09.0" and not header & 128:
            raise ValueError("lost multifunction bit")
        if device["qdev_id"] == "usb" and (code != "0c0330" or device["bus"] == 0):
            raise ValueError("downstream xHCI class or bus mismatch")
        for region in device["regions"]:
            index, start = region["bar"], region["address"]
            if not 0 <= index < 6 or start <= 0:
                continue
            kind = "i" if region["type"] == "io" else "q" if region["mem_type_64"] else "m"
            kind += "p" if region.get("prefetch") else "-"
            if bars.get((addr, index)) != (kind, start):
                raise ValueError(f"BAR {addr} {index}: {bars.get((addr, index))} vs {region}")
            checked.add((addr, index))
            high |= kind.startswith("q") and start > 0xffffffff
        if "pci_bridge" in device:
            bridge = device["pci_bridge"]
            layout = bridge["bus"]
            expected = f"{layout['number']:02x}{layout['secondary']:02x}{layout['subordinate']:02x}"
            if numbers != expected or header & 127 != 1:
                raise ValueError(f"bridge buses {addr}: {numbers} vs {layout}")
            for child in bridge.get("devices", []):
                visit(child)

    for bus in buses:
        for entry in bus["devices"]:
            visit(entry)
    if (len(seen) <= 28 or seen != set(found) or not high or "0000:00:09.1" not in seen or
            not re.search(rf"(?m)^PCI functions: {len(seen)}$", log)):
        raise ValueError(f"PCI inventory mismatch extra={set(found) - seen} high BAR={high}")
    print(f"QMP verified {len(seen)} PCI functions and {len(checked)} decoded BARs")


def compare_access_paths(ecam: Path, ports: Path) -> None:
    """Compare the complete enumeration, including BARs omitted by query-pci."""
    def inventory(path: Path, marker: str) -> list[str]:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        if marker not in lines:
            raise ValueError(f"missing {marker} in {path}")
        return [line for line in lines if line.startswith(("BDF ", "BAR "))]

    entries = inventory(ecam, "PCI ECAM windows: 1")
    if not entries or entries != inventory(ports, "PCI config: CF8/CFC"):
        raise ValueError("PCI enumeration differs between ECAM and CF8/CFC")
    print(f"ECAM and CF8/CFC agree on all {len(entries)} function and BAR records")


def verify(command: list[str], serial: Path, timeout: int) -> None:
    deadline = time.monotonic() + timeout
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as guest:
        try:
            monitor = Monitor(guest, deadline)
            while guest.poll() is None and time.monotonic() < deadline:
                log = serial.read_text(encoding="utf8", errors="replace") if serial.exists() else ""
                if "[PANIC]" in log or "[EXCEPTION]" in log:
                    raise ValueError(f"PCI guest fault: {log[-250:]}")
                if "Desktop ready" in log and "BSP idle interrupt wakeup: verified" in log:
                    compare(log, monitor.query_pci())
                    return
                time.sleep(0.05)
            raise ValueError("PCI guest stopped or timed out before reaching the desktop")
        finally:
            guest.kill()
            guest.wait(timeout=5)
