"""Test the real virtio-gpu PCI function in a disposable QEMU machine."""

import os
import socket


def verify_devices(monitor, firmware):
    displays = [d for bus in monitor.query_pci() for d in bus["devices"]
                if d["class_info"]["class"] >> 8 == 3]
    classes = sorted(d["class_info"]["class"] for d in displays)
    vga = any(d["class_info"]["class"] == 0x300 and
              (d["id"]["vendor"], d["id"]["device"]) == (0x1234, 0x1111) for d in displays)
    if vga == firmware and classes == ([0x300, 0x380] if firmware else [0x380]):
        for d in displays:
            if (d["bus"] == 0 and d["slot"] == 8 and d["function"] == 0 and
                    d["qdev_id"] == "scenevideo" and d["class_info"]["class"] == 0x380 and
                    (d["id"]["vendor"], d["id"]["device"]) == (0x1af4, 0x1050)):
                return d
    raise ValueError(f"unexpected GPU topology {displays}")


def listen(command):
    # QEMU connects to the test harness. Never expose a guest control port.
    endpoint = socket.socket()
    try:
        endpoint.bind(("127.0.0.1", 0))
        endpoint.listen(1)
        endpoint.settimeout(5)
        command.extend(["-qtest", f"tcp:127.0.0.1:{endpoint.getsockname()[1]}",
                        "-qtest-log", os.devnull])
        return endpoint
    except BaseException:
        endpoint.close()
        raise


def reset(monitor, endpoint, *, disconnect=False, firmware=False):
    monitor.stop()
    try:
        # Use BAR4 only after OVMF has finished assigning PCI resources.
        # QEMU maps modern common configuration at offset zero.
        device = verify_devices(monitor, firmware)
        region = next((r for r in device["regions"] if r["bar"] == 4), None)
        if not region or region["type"] != "memory" or region["address"] <= 0 or region["size"] < 56:
            raise ValueError(f"invalid virtio PCI region {region}")
        base = region["address"]
        channel, _ = endpoint.accept()
        with channel, channel.makefile("rb") as reader:
            channel.settimeout(3)

            def request(line, value=None):
                channel.sendall((line + "\n").encode("ascii"))
                fields = reader.readline(128).split()
                if (fields[:1] != [b"OK"] or len(fields) != (1 if value is None else 2) or
                        (value is not None and int(fields[1], 0) != value)):
                    raise ValueError(f"QTest {line} returned {fields}")

            request(f"readw {base + 18:#x}", 2)
            request(f"readb {base + 20:#x}", 15)
            if disconnect:
                # The VM is stopped, so the guest cannot race the PCI port pair.
                # Save the config address and touch only the verified 00:08.0.
                channel.sendall(b"inl 0xcf8\n")
                reply = reader.readline(128).split()
                if len(reply) != 2 or reply[0] != b"OK":
                    raise ValueError(f"QTest PCI config address returned {reply}")
                saved = int(reply[1], 0)
                try:
                    request("outl 0xcf8 0x80004004")
                    request("inw 0xcfc", 0x406)
                    request("outw 0xcfc 0x400")
                    request("inw 0xcfc", 0x400)
                finally:
                    request(f"outl 0xcf8 {saved:#x}")
            else:
                request(f"writeb {base + 20:#x} 0")
                request(f"readb {base + 20:#x}", 0)
    finally:
        monitor.resume()
