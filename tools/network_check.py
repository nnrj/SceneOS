"""A private Ethernet segment for a disposable VM, with an independent packet oracle."""

from __future__ import annotations

from pathlib import Path
import socket
from struct import pack, unpack_from
import subprocess
import time

CLIENT = bytes.fromhex("525400123456")
ROUTER = bytes.fromhex("020000000001")
GUEST = socket.inet_aton("192.0.2.15")
GATEWAY = socket.inet_aton("192.0.2.1")
DNS = socket.inet_aton("192.0.2.2")
REMOTE = socket.inet_aton("198.51.100.10")
ALL = b"\xff" * 4
PROBE = b"\x48\x01\x00\x01SceneOS inbound echo!"


def check(ok, why):
    if not ok:
        raise ValueError("Ethernet peer: " + why)


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    words = sum(unpack_from("!%dH" % (len(data) // 2), data))
    while words >> 16:
        words = (words >> 16) + (words & 65535)
    return ~words & 65535


def pseudo(src, dest, protocol, length):
    return src + dest + pack("!BBH", 0, protocol, length)


def options(data):
    fields = {}
    while data:
        key, data = data[0], data[1:]
        if key == 255:
            return fields
        if key:
            check(data and 1 + data[0] <= len(data), "bad DHCP option length")
            fields[key], data = data[1:1 + data[0]], data[1 + data[0]:]
    raise ValueError("DHCP options did not terminate")


class Peer:
    def __init__(self, wire):
        self.wire = wire
        self.sent = set()
        self.exchanges = 0
        self.domains = set()
        self.retry = False
        self.listener = 0
        self.expiring = self.reacquire = False
        self.xid = b""

    def send(self, kind, data, broadcast=False):
        mac = b"\xff" * 6 if broadcast else CLIENT
        frame = (mac + ROUTER + pack("!H", kind) + data).ljust(60, b"\0")
        self.wire.sendall(pack("!I", len(frame)) + frame)

    def ip(self, protocol, data, src=REMOTE, dest=GUEST, bad=False):
        header = pack("!BBHHHBBH4s4s", 0x45, 0, len(data) + 20, 71, 0x4000, 61, protocol, 0, src, dest)
        crc = checksum(header) ^ int(bad)
        self.send(0x0800, header[:10] + pack("!H", crc) + header[12:] + data, dest == ALL)

    def udp(self, port, target, data, src=REMOTE, dest=GUEST, bad=False):
        length = len(data) + 8
        header = pack("!HHH", port, target, length)
        crc = checksum(pseudo(src, dest, 17, length) + header + b"\0\0" + data) or 65535
        self.ip(17, header + pack("!H", crc ^ (0x0080 if bad else 0)) + data, src, dest)

    def echo(self, kind, payload, bad=False):
        data = pack("!BB", kind, 0)
        crc = checksum(data + b"\0\0" + payload)
        self.ip(1, data + pack("!H", crc ^ int(bad)) + payload)

    def dhcp(self, src, dest, data):
        check(len(data) >= 244 and data[:3] == b"\1\1\6" and data[28:34] == CLIENT and
              data[236:240] == b"\x63\x82\x53\x63", "invalid BOOTP header")
        request = options(data[240:])
        check(request.get(61) == b"\1" + CLIENT, "wrong client id")
        xid = data[4:8]
        renew = src == GUEST
        kind = request.get(53)
        if renew:
            check(dest in (GATEWAY, ALL) and xid != self.xid and kind == b"\3" and
                  data[12:16] == GUEST and 50 not in request and 54 not in request, "bad renewal")
            if self.expiring:
                self.sent.add("rebind" if dest == ALL else "unanswered")
                return
            check(dest == GATEWAY, "premature broadcast renewal")
            self.sent.add("renew")
        else:
            check(src == bytes(4) and dest == ALL and data[10] & 128, "bad initial broadcast")
            if kind == b"\1":
                if self.expiring:
                    check(xid != self.xid and "rebind" in self.sent, "bad lease expiry")
                    self.expiring, self.reacquire = False, True
                    self.xid = xid
                    self.sent.add("reacquire")
                if not self.xid:
                    # Lose just the first DISCOVER to force a retransmission.
                    self.xid = xid
                    return
                check(self.xid == xid, "retry changed transaction id")
                self.sent.add("discover")
            else:
                check(xid == self.xid and kind == b"\3" and request.get(50) == GUEST and
                      request.get(54) == GATEWAY, "wrong DHCP request")
                self.sent.add("request")
        header = bytearray(240)
        header[:3], header[4:8] = b"\2\1\6", xid
        header[16:20], header[28:34], header[236:240] = GUEST, CLIENT, data[236:240]
        fields = b"\x35\x01" + (b"\2" if kind == b"\1" else b"\5")
        fields += b"\x36\4" + GATEWAY + b"\1\4\xff\xff\xff\0\3\4" + GATEWAY + b"\6\4" + DNS
        fields += b"\x33\4" + pack("!I", 180 if self.reacquire else 6)
        if not self.reacquire:
            fields += b"\x3a\4\0\0\0\2\x3b\4\0\0\0\4"
        reply = bytes(header) + fields + b"\xff"
        if kind == b"\1":
            header[4] ^= 1
            self.udp(67, 68, bytes(header) + fields + b"\xff", GATEWAY, ALL)
            self.udp(67, 68, reply[:-1] + b"\x33\x04\x00", GATEWAY, ALL)
        self.udp(67, 68, reply.ljust(300, b"\0"), GATEWAY, GUEST if renew else ALL)
        if kind == b"\3" and not renew and not self.reacquire:
            self.echo(8, PROBE)  # No gateway ARP entry in the guest yet.

    def arp(self, mac, data):
        check(len(data) >= 28 and data[:6] == b"\0\1\x08\0\6\4" and
              data[8:18] == CLIENT + GUEST, "bad ARP header or sender")
        target = data[24:28]
        if data[6:8] == b"\0\2":
            check(mac == ROUTER and data[18:28] == ROUTER + GATEWAY, "bad ARP reply")
            self.sent.add("reply")
            return
        check(mac == b"\xff" * 6 and data[6:8] == b"\0\1", "bad ARP request")
        if target == socket.inet_aton("192.0.2.100"):
            self.sent.add("timeout")
            return
        check(target in (GATEWAY, DNS), "off-subnet traffic did not resolve via gateway")
        base = data[:6]
        self.send(0x0806, base + b"\0\2" + ROUTER + target + CLIENT + GUEST)
        if "arp" not in self.sent:
            self.send(0x0806, base + b"\0\1" + ROUTER + GATEWAY + bytes(6) + GUEST, True)
            self.sent.add("arp")

    def dns(self, port, packet):
        check(port >= 49152 and len(packet) >= 18 and
              packet[2:12] == pack("!5H", 0x100, 1, 0, 0, 0) and
              packet[-4:] == b"\0\1\0\1", "invalid DNS request")
        label = packet[13:13 + packet[12]]
        check(packet[13 + len(label):-4] == b"\4test\0", "expected one .test name")
        self.domains.add(label)
        q = packet[12:]
        xid = packet[:2]
        ptr = b"\xc0\x0c"
        suffix = pack("!H", 0xc000 | (13 + len(label)))

        def record(owner, kind, data):
            return owner + pack("!HHIH", kind, 1, 60, len(data)) + data

        def answer(*records, flags=0x8180):
            return xid + pack("!5H", flags, 1, len(records), 0, 0) + q + b"".join(records)

        valid = answer(record(ptr, 1, REMOTE))
        wrong = answer(record(ptr, 1, GATEWAY))
        if label == b"alias":
            if not self.retry:
                self.retry = True
                return
            canonical = b"\4host" + suffix
            result = answer(record(b"\4junk" + suffix, 1, GATEWAY),
                            record(canonical, 1, REMOTE), record(ptr, 5, canonical))
        elif label == b"step":
            result = answer(record(ptr, 5, b"\4host" + suffix))
        elif label == b"missing":
            result = answer(flags=0x8183)
        elif label == b"empty":
            result = answer()
        elif label == b"cycle":
            result = answer(record(ptr, 5, ptr))
        elif label == b"large":
            result = answer(flags=0x8380)
        elif label == b"source":
            self.udp(53, port, wrong, GATEWAY)
            self.udp(54, port, wrong, DNS)
            self.udp(53, port, bytes([wrong[0] ^ 1]) + wrong[1:], DNS)
            result = valid
        elif label == b"invalid":
            self.udp(53, port, wrong.replace(b"invalid", b"unknown"), DNS)
            offset = 12 + len(q)
            self.udp(53, port, answer(record(pack("!H", 0xc000 | offset), 1, GATEWAY)), DNS)
            self.udp(53, port, wrong[:-1], DNS)
            result = valid
        elif label == b"silent":
            return
        else:
            check(label == b"host", "unexpected DNS name")
            result = valid
        self.udp(53, port, result, DNS)

    def input(self, frame):
        check(60 <= len(frame) <= 1514 and frame[6:12] == CLIENT, "bad Ethernet source or length")
        mac = frame[:6]
        p = frame[14:]
        if frame[12:14] == b"\x08\6":
            self.arp(mac, p)
            return
        check(frame[12:14] == b"\x08\0" and len(p) >= 20 and p[0] == 69, "unexpected protocol")
        length = int.from_bytes(p[2:4], "big")
        check(28 <= length <= len(p) and not checksum(p[:20]) and p[8] and p[6:8] == b"@\0",
              "invalid IPv4 header")
        src, dest, data = p[12:16], p[16:20], p[20:length]
        check(mac == (b"\xff" * 6 if dest == ALL else ROUTER), "wrong next hop")
        if p[9] == 1:
            check(src == GUEST and dest == REMOTE and not data[1] and not checksum(data), "bad ICMP")
            if data[0] == 8:
                self.echo(0, data[4:], bad=True)
                self.echo(0, data[4:])
                self.sent.add("ping")
            else:
                check(not data[0] and data[4:] == PROBE, "echo response mismatch")
                self.sent.add("echo")
            return
        port, target, n, crc = unpack_from("!4H", data)
        check(p[9] == 17 and n == len(data) and crc and
              not checksum(pseudo(src, dest, 17, n) + data), "bad UDP checksum or length")
        if (port, target) == (68, 67):
            self.dhcp(src, dest, data[8:])
            return
        if dest == DNS and target == 53 and src == GUEST:
            self.dns(port, data[8:])
            return
        check(src == GUEST and dest == REMOTE, "wrong UDP route")
        if target == 9002:
            check(port == 7000 and data[8:] == b"expire" and "renew" in self.sent,
                  "unexpected lease test")
            self.expiring = True
            self.listener = 0
            return
        if target == 9000:
            check(port >= 49152 and data[8:] == b"send to peer", "net send payload mismatch")
            self.sent.add("send")
            self.listener = time.monotonic() + 0.15
            return
        i = self.exchanges
        size = 1472 if i == 71 else i * 43 % 1472
        check((port, target) == (7000, 7001) and i < 72 and n == 8 + size and
              data[8:] == bytes((i + 7 * j) & 255 for j in range(size)), "UDP payload mismatch")
        if not i:
            self.udp(target, port, b"bad", bad=True)
            self.ip(17, data, bad=True)
        self.udp(target, port, data[8:])
        self.exchanges += 1

    def step(self):
        if self.listener and time.monotonic() >= self.listener:
            self.udp(9000, 9001, b"Incoming datagram from peer\n")
            self.listener = time.monotonic() + 0.3
            self.sent.add("listen")

    def finish(self):
        check(self.domains == set(b"silent missing empty cycle large alias step host source invalid".split()),
              "missing DNS requests")
        required = {"discover", "request", "renew", "arp", "reply", "ping", "echo",
                    "listen", "send", "timeout", "unanswered", "rebind", "reacquire"}
        check(self.exchanges == 72 and not required - self.sent,
              f"missing {required - self.sent}, got {self.exchanges} datagrams")


def exchange(process, wire, serial, deadline):
    wire.settimeout(0.1)
    wire.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    peer = Peer(wire)
    buf = bytearray()
    while process.poll() is None and time.monotonic() < deadline:
        try:
            data = wire.recv(65536)
            check(data, "link closed")
            buf.extend(data)
        except socket.timeout:
            pass
        log = serial.read_bytes() if serial.is_file() else b""
        check(b"[PANIC]" not in log and b"[EXCEPTION]" not in log and b"net_test failed" not in log,
              "guest failed, see serial log")
        while len(buf) >= 4:
            n = int.from_bytes(buf[:4], "big")
            check(0 < n <= 65535, "bad socket frame length")
            if len(buf) < 4 + n:
                break
            frame = bytes(buf[4:4 + n])
            del buf[:4 + n]
            if b"netd IPv4 service ready" in log:
                peer.input(frame)
        peer.step()
        if b"Init process reaped" in log and b"BSP idle interrupt wakeup: verified" in log:
            peer.finish()
            return
    raise ValueError(f"network smoke stopped with {peer.exchanges} datagrams and {sorted(peer.sent)}")


def verify(command, serial: Path, timeout: int) -> None:
    deadline = time.monotonic() + timeout
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(min(10, timeout))
        args = [s.replace("{port}", str(server.getsockname()[1])) for s in command]
        with subprocess.Popen(args, cwd=Path(__file__).resolve().parent.parent,
                              stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL) as process:
            try:
                wire, _ = server.accept()
                with wire:
                    exchange(process, wire, serial, deadline)
            finally:
                if process.poll() is None:
                    process.kill()
