# Network devices, IPv4 and private peer checks

```powershell
.\run.ps1 --net
.\run.ps1 --net e1000 --console
python tools/scenectl.py smoke --network --cpus 4 --virtio-disk --lapic-scheduler
python tools/scenectl.py smoke --network --net e1000 --pic --tsc-clock --pci-ports --preset release
python tools/scenectl.py smoke --desktop --net --cpus 2
python tools/scenectl.py smoke --headless --net e1000
```

Networking is opt-in. `run --net` selects QEMU user networking with virtio-net
by default and no forwarded host ports. Clients can send outbound traffic.
Use the [network commands and API](../api/network.md) in either terminal.
`image --net` adds the same boot option. Provide a matching PCI device in the VM.

- `net info` reports link, address, gateway, DNS and counters. Wait for a lease in place of 0.0.0.0.
- `net resolve example.org` queries IPv4 addresses. `net ping` and `net send` also accept hostnames.
- `net ping 10.0.2.15` checks local echo at the usual QEMU lease. The user backend limits external ICMP.
- `net send 192.0.2.10 9000 "hello there"` sends one UDP packet. Substitute a peer you control.
- `net listen 9000` waits up to five seconds and writes one unmodified datagram to stdout. Inbound traffic from outside needs separate network configuration.

## Implementation and limits

Both drivers share PCI ownership, MMIO, DMA and release rules. Modern 1af4:1041
uses one pair of split virtqueues without offloads or merging, with up to 32
descriptors each. MSI-X counts interrupts and the event loop checks completions.
PIC forces polling. Each non-merged completion delivers a single buffer. Local
QEMU 11.0.50 left the receive count at zero. Accept zero or one while still
checking frame length and index. 8086:100e uses BAR0, two 32-entry legacy
descriptor rings, masked INTx and polling. On service exit, reset and stop bus
mastering before freeing DMA. Retain resources if shutdown cannot be confirmed.

`netd` runs on the BSP, processes at most 32 frames and eight requests per turn
and waits for requests with a short deadline when idle. DHCPv4 handles a direct
server, retries, unicast renewal, broadcast rebinding, NAK and expiry. There are
16 ARP entries, one connected subnet and one default route. Up to four echo replies
can wait for next-hop resolution. IPv4 uses a fixed 20-byte header and MTU 1500,
rejects fragments and checks IP, ICMP and nonzero UDP checksums. VLAN, IPv6, DHCP
relays and address conflict detection are outside this stage.
Physical NICs are unverified.

`run --net` also attaches QEMU rng-builtin and modern virtio-rng. Its driver shares
the virtio PCI transport, offers one writable 256-byte buffer on queue zero, consumes
only the completed length and clears consumed bytes. The DNS client matches server,
port, ID, question name, type and class. It follows aliases by owner. Decompression
allows only bounded backward jumps and checks every field. UDP replies are limited
to 512 bytes. Provide virtio-rng separately with a standalone image. See
[Virtio 1.2 §5.4](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html), [DNS format](https://www.rfc-editor.org/rfc/rfc1035.html)
and [response matching](https://www.rfc-editor.org/rfc/rfc5452.html).

## TCP request and response

Boot with `.\run.ps1 --net` and open two terminals. Run the first command in one,
wait for the listener message, then run the second in the other. Use the guest
address shown by `net info`.

```sh
echo response | net serve 8033 | upper > /data/request.txt
```

```sh
echo my request | net connect 10.0.2.15 8033 > /data/reply.txt
```

`cat /data/request.txt` should print `MY REQUEST` and `cat /data/reply.txt`
should print `response`. The client sends stdin, half closes, then writes the
response to stdout. The server reads the entire request before sending stdin,
one connection per launch. Use files or pipes. Accept, connect and individual
network reads and writes each allow 30 seconds. Traffic is plaintext.

`netd` implements active and passive handshakes, MSS negotiation, cumulative ACKs,
window updates, zero-window probes, out-of-order buffering and overlap trimming.
The retransmission timer uses RTT and variation, skips ambiguous samples and backs
off. The congestion window uses slow start, congestion avoidance and conservative
recovery that fills gaps after partial ACKs. Active close reserves each tuple for
240 seconds, retaining a connection slot when all 128 retirement records are busy.
Duplicate FINs trigger another ACK. No window scaling, timestamps or SACK.
Hardware, sustained congestion, public interoperability and full RFC compliance
remain unverified.

[RFC 9293](https://www.rfc-editor.org/rfc/rfc9293.html) · [RFC 6298](https://www.rfc-editor.org/rfc/rfc6298.html) · [RFC 5681](https://www.rfc-editor.org/rfc/rfc5681.html) · [RFC 7766](https://www.rfc-editor.org/rfc/rfc7766.html)

## Checks

`smoke --net` uses restrict=on and requires the device mode, service and DHCP lease.
Serial tests also execute `net info | upper` and temporarily forward an ephemeral
127.0.0.1 port to guest port 8033. A host TCP client checks the normal shell tools,
half-close and file contents. Without a NIC, check the offline message.
`smoke --network` attaches a Python peer listening only on an ephemeral 127.0.0.1
port to QEMU Ethernet frames. No external network is involved. Only this test build
includes the test client and a request to stop the service.

1. Drop the first discovery. Check retries, transaction ID, options and addresses.
   Inject a wrong ID and a short option. Acknowledge one renewal, then withhold
   replies. Verify rebinding, wake on expiry, reacquisition, port reuse and stale handles.
2. Initiate echo before ARP resolution. Verify ARP in both directions, routed echo and
   timeout. Compare all bytes in 72 UDP rounds including empty, odd and maximum sizes.
   Check corrupted checksums, short-buffer retries and queue overflow.
3. Exercise service impersonation, raw frame denial, endpoint ownership, capacity
   and fault cleanup. Run real `net` children. Verify MSI-X delivery, service
   deregistration, device release and zero process and file slab usage.
4. Limit the source to 97 bytes per 5 ms to check short reads, replenishment, bounds
   and copy failure. Shell checks the missing device. The peer serves eleven .test
   names to exercise retries, compressed and unordered aliases, follow-up questions,
   source, port, wrong ID, wrong question, truncation, empty responses and pointer loops.
   These tests never use public DNS.
5. Check DNS TCP fallback, a split length prefix and oversized rejection. Two local
   processes exchange 24891 bytes each way. The external peer checks a 12033-byte
   send, 2933-byte out-of-order reply, sequence wrap, overlaps, reset, refusal,
   closed windows, retransmission, duplicate FIN, passive open and final close.
   Independently inspect the real shell pipeline outputs, chains and both FAT copies.

[Virtio 1.2 §5.1](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html) · [Intel 8254x](https://www.intel.com/content/dam/doc/manual/pci-pci-x-family-gbe-controllers-software-dev-manual.pdf) · [QEMU](https://www.qemu.org/docs/master/system/invocation.html) · [ARP](https://www.rfc-editor.org/rfc/rfc826.html) · [IPv4](https://www.rfc-editor.org/rfc/rfc791.html) · [ICMP](https://www.rfc-editor.org/rfc/rfc792.html) · [UDP](https://www.rfc-editor.org/rfc/rfc768.html) · [DHCP](https://www.rfc-editor.org/rfc/rfc2131.html) · [DHCP options](https://www.rfc-editor.org/rfc/rfc2132.html)
