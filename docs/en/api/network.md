# IPv4 service, UDP and TCP

[Startup and checks](../development/network.md) · [Requests](process.md) · [Boot options](boot-contract.md)

## Service boundary

Only the kernel registers a live boot process with parent PID zero as a public service.
`service_pid(SCENE_SERVICE_NETWORK)` uses call 47 with service number 1 and all other
arguments zero. It returns a PID, -19 for an absent or exited service, or -22 for an
unknown number. Exit removes the entry and wakes callers. Public access covers
synchronous requests only. Launching another `/bin/netd` grants no registration or frame access.

Call 48 takes an operation, address and size followed by zeros. Only the registered
network process from this boot can use it. Other callers get -13. The BSP operates
the device. Bad copies return -14. A queue error returns -5 and disables the device.
Frames contain 14 to 1514 bytes excluding FCS. User processes have no DMA mappings.

| Operation | Address and size | Result |
| --- | --- | --- |
| 0 INFO | 40-byte `scene_nic_info` | Zero and the MAC, type, link, received and transmitted counts, driver drops and interrupt count |
| 1 RECEIVE | 1514-byte buffer | Frame length, -11 when empty. A failed copy retains one frame for retry |
| 2 TRANSMIT | Frame and actual length | Queued byte count. Checks source MAC and pads short frames to 60 with zeros. -11 when full, -100 when down |
| 3 ALIVE | PID in place of address and size zero | One for a live mailbox, zero otherwise, for endpoint reclamation |

## User programs

Include `<net.h>` and link `user/libc/net.c`, plus `user/libc/dns.c` for resolution.
Addresses and ports are host integers,
e.g. `0xc000020f` for 192.0.2.15. Clear reserved in `struct net_peer`. Failures
return negative errors and set errno. Deadlines are absolute monotonic nanoseconds,
with -110 on timeout. Zero returns -11 without submission. Info, open and close use two seconds.

| Call | Success |
| --- | --- |
| `net_parse_ipv4(text, &ip)` | One for four valid decimal octets, otherwise zero |
| `net_resolve(name, deadline, &ip)` | IPv4 literal or ASCII hostname to first A record, returns zero |
| `net_info(&info)` | Zero and NIC details, address, mask, gateway, first DNS, lease seconds left, renewals, invalid packets and overflows. Zero address means no lease |
| `net_ping(ip, deadline, &ns)` | Zero after a matching ICMP response, optional round trip in nanoseconds |
| `udp_open(port)` | Positive handle. Port zero chooses 49152 through 65535. Explicit ports start at 1024. -98 if taken |
| `udp_send(handle, &peer, data, n, deadline)` | Queued byte count from 0 to 1472. -101 if off-link with no gateway |
| `udp_receive(handle, &peer, data, capacity, deadline)` | Datagram length with optional sender. -90 retains the entire packet if the buffer is short |
| `udp_close(handle)` | Zero, releases the port and discards unread packets |

Only the owning PID may use a handle. Handles are never recycled. Stale or foreign
handles return -9. There are 32 endpoints and 32 pending requests. Each endpoint holds
four datagrams in arrival order and drops new arrivals on overflow. Exited owners
are reclaimed before the next open or during a periodic sweep. Loss of link or lease
cancels waits with -100 and clears endpoints. Queuing does not guarantee delivery.
A timeout cannot retract a frame already given to the device.

## Name resolution

Literals convert locally. Hostnames allow a trailing dot, up to 63 bytes per label
and 255 bytes on the wire. Use the first DHCP DNS server, follow at most eight
aliases under a single absolute deadline and send at most three UDP questions per
name. The [random source](process.md) supplies ports and transaction IDs.
No address or DNS returns -100, absent entropy -19, missing name or record -2,
alias loops and server errors -5. A UDP response with TC triggers TCP retry to
the same server. Read a two-byte length prefix and return -90 above 4096 bytes.
Errors leave the output untouched.
There is no cache, suffix search or DNSSEC validation.

## TCP streams

Use the same `<net.h>` and synchronous requests. Only the owning PID can use a
handle. Address and port representations match UDP. Port spaces are independent.
Deadlines use absolute monotonic nanoseconds. Listen, shutdown and close use two seconds.

| Call | Result |
| --- | --- |
| `tcp_connect(&peer, deadline)` | Positive handle after handshake. Refusal returns -111. Timeout cancels the handshake |
| `tcp_listen(port)` | Listener handle on a local port from 1024 to 65535. Rebinding returns -98 |
| `tcp_accept(listener, &peer, deadline)` | Separate connected handle and optional peer. Closing the listener preserves accepted connections |
| `tcp_write(handle, data, size, deadline)` | Bytes queued, possibly short. Waits for space. Returns -32 after write shutdown |
| `tcp_read(handle, data, capacity, deadline)` | Ordered bytes, possibly short. With nonzero capacity, zero signals EOF after all data has been read |
| `tcp_shutdown(handle)` | Stop writes, send FIN after draining. Reads remain available |
| `tcp_close(handle)` | Release the handle. Unread data causes reset. Otherwise the service drains and closes in the background |

Each read or write moves at most 1472 bytes. Loop over longer streams. A successful
write means the service accepted data. Wait for an application response to confirm
processing. A reset returns -104, a wrong handle type -107 and a stale or foreign
handle -9. A timed out read consumes no data. Unaccepted connections and half-open
connections share a four-entry backlog. There are 24 TCP slots including listeners,
handshakes and closing connections. Each connection has separate 8192-byte send and
receive rings. Exit reclamation and lease invalidation follow the UDP rules.

## Protocol

`user/network/protocol.h` defines version 1. Requests and replies use a native-endian
32-byte header and the indicated payload. It holds 32-bit version, method, handle and
result, an eight-byte peer, then 32-bit length and capacity. Requests set result to zero.
Send data follows the header. Replies carry a result and optional status, round trip or
datagram. The service checks size, version, method, reserved bits and lengths, and uses
the kernel-supplied sender as identity. Clients check reply origin and length. Pending
requests use one-shot tokens for liveness checks and replies.
