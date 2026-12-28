# Input core and PS/2 devices

The input core separates device bytes from consumers. `input.c` starts with
64 static slots, a FIFO of events and a free list. Keyboard IRQ1 and mouse
IRQ12 serialize on the BSP. Each pop returns one reusable slot. Overflow drops
the new event, increments a counter and preserves queued events and their IDs.

At 75% occupancy the queue records pressure. Bootstrap attempts to double
capacity on its next maintenance pass even if a consumer has drained the burst.
A 4,096-event ceiling bounds heap usage under sustained traffic. Allocation and
slot linking run in ordinary context. Only when the entire batch is ready does
the caller mask interrupts to splice it into the current free list. Events never
move. Failure frees all private blocks. IRQs never allocate, so a burst can
still overflow before maintenance. An empty queue releases additional storage
after 100 quiet PIT ticks.

`smoke --thread-wait` grows the queue while the consumer is blocked, then
checks IRQ wakeups and lossless delivery of seven events. A separate stress
test forces partial growth rollback with a conflicting mapping, fills the queue
with mixed pointer and key events, checks exactly one excess drop and slot
reuse, and verifies that heap, page tables and physical pages recover.

This first implementation assumes non-nested maskable interrupt handlers, one
consumer, one BSP, and x86's ordered memory model. Although two devices publish
events, the interrupt gate serializes their producer execution. It is not an
SMP-safe general-purpose queue. A worker serving the desktop's INPUT call
consumes it with interrupt exclusion. Other CPUs or concurrent producers
would need explicit atomic ordering. The desktop handles focus routing.

The i8042 driver disables the first port while configuring it, flushes stale
output, enables first-port interrupts and translation, enables scanning, then
attaches IRQ1 through the core IRQ registry. Its bounded polling loops fail
initialization instead of hanging forever. The interrupt handler drains up to
16 keyboard bytes, ignores auxiliary-device data, decodes common Set 1 and
extended keys, tracks left/right modifiers and Caps Lock, and publishes key
press, release, and repeat events.

The driver deliberately does not produce characters. In ordinary consumer
context, `core/text_input.c` applies an explicit US layout to semantic presses,
producing `scene_text_event` with the source sequence and repeat flag. Letters
use Shift XOR Caps; only Shift affects digits/punctuation. Ctrl/Alt chords,
releases, and editing/navigation keys produce no text. Translation reads the
event's modifier snapshot without maintaining a second key-state tracker,
running inside IRQs, or adding a producer to the raw queue. The consumer
owns the resulting text.

The initial layout covers 26 letters, ten digits, US punctuation, and space,
emitting the printable ASCII subset of Unicode scalars. A separate UTF-8
encoder supports 1–4 byte scalar encoding and rejects surrogates, out-of-range
values, and insufficient buffers without partial writes. It follows
[RFC 3629](https://www.rfc-editor.org/rfc/rfc3629) and performs no normalization,
UTF-8 decoding, or input-method processing. Unicode composition, dead keys,
AltGr, more layouts, and input methods remain future text-service work. PS/2
still lacks Pause/Print Screen sequences, LEDs, hot-plug recovery, and multiple
keyboards.

The shared controller enables both i8042 ports and verifies response origin.
Command/data polling is limited to boot initialization with IF clear; calls
with IF set fail instead of racing IRQ readers. Manually clearing IF does not
make this a supported runtime transaction API. Boot polling still discards stale
output from the other port; concurrent transactions and hot-plug recovery are
not provided.

The mouse restores defaults with streaming disabled, probes IntelliMouse with
sample rates 200, 100, 80, then queries its ID: 0 selects three-byte packets,
3 selects four. The sequence and fields follow
[Microsoft's PS/2 protocol description](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/keyboard-and-mouse-hid-client-drivers#activating-buttons-4-5-and-wheel-on-ps2-mice).
Every command/argument needs an ACK; the controller retains up to three RESEND
attempts. Unknown IDs, timeouts, and command errors fail initialization without
guessing packet length. Streaming starts after protocol selection and IRQ12
registration.

A separate decoder retains partial packets across IRQs, checks the tag only at
packet start, and rejects overflow packets without changing prior button state.
X/Y use the header sign and data byte as a nine-bit value, with Y converted to
positive-down. The fourth byte is a full signed eight-bit wheel value, converted
to positive-up/negative-down device detents in `wheel_delta`. Current/changed
left, right, and middle button masks retain their contract. No-change packets
count as received but are not queued. A full queue still advances device button
state; consumers must account for the drop counter. Explorer ID 4, horizontal
scrolling, absolute input, and full recovery after lost bytes remain unsupported.

Use `python tools/scenectl.py smoke --keyboard --timeout 10` to build the
self-test kernel and inject `A` with QEMU Monitor. Success proves the emulator
device, IRQ1 route, decoder, and queue as one path.

Use `python tools/scenectl.py smoke --mouse --timeout 10` to inject relative
motion and prove the second controller port, IRQ12 route, packet decoder, and
pointer-event path.

Wheel and three-byte compatibility acceptance:

```powershell
python tools/scenectl.py smoke --mouse-wheel --timeout 15
python tools/scenectl.py smoke --mouse-wheel --pic --timeout 15
python tools/scenectl.py smoke --mouse-basic --timeout 15
python tools/scenectl.py smoke --mouse-basic --pic --timeout 15
python tools/scenectl.py smoke --preset release --mouse-wheel --timeout 15
```

Both tests cover negotiation success/failure, ID 0 fallback, unknown IDs, all
nine-bit X/Y and eight-bit wheel values, button transitions, partial packets,
and overflow. Readiness markers then gate bidirectional motion and three-button
press/release injection. Wheel mode also injects both scroll directions. The
tests require 7 / 9 events respectively, exact fields, and no loss. HMP
`mouse_move` uses positive dz for up, opposite to the PS/2 wire byte; see the
[QEMU HMP implementation](https://github.com/qemu/qemu/blob/master/ui/ui-hmp-cmds.c).
`--mouse-basic` skips probing and requires reported ID 0 for compatibility tests
in a fresh QEMU; it never treats an existing four-byte mode as three-byte.
Fallback for a device that declines wheel activation is covered by scripted
transport tests, not physical hardware. Normal builds probe wheels and disable
all self-tests.

Text-path acceptance:

```powershell
python tools/scenectl.py smoke --text-input --timeout 15
python tools/scenectl.py smoke --text-input --pic --timeout 15
python tools/scenectl.py smoke --text-input --tsc-clock --timeout 15
python tools/scenectl.py smoke --preset release --text-input --timeout 15
```

A separate self-test unit first checks every letter/modifier combination,
symbols/Caps, repeat, non-text keys, and unchanged output on invalid arguments.
UTF-8 checks cover length boundaries, Chinese/supplementary-plane values,
surrogates, and short buffers. The runner then injects 15 key groups through
[QEMU Monitor](https://www.qemu.org/docs/master/system/monitor.html), including
left/right Shift, Caps toggles, Ctrl/Alt chords, space, Enter, Backspace, and an
extended arrow key. Each group must finish all presses/releases before the
guest emits the next readiness marker. The runner matches whole serial lines
before sending each command, so steps 1 and 10 cannot be confused.

Success requires `aAAa!b Z`, exactly eight text events, correct source sequences,
ordered raw events, and no queue loss. IRQ/device drivers still publish only
raw events; the test consumes them and calls the translator. Missing markers,
kernel faults, early process exit, or timeout fail the test and clean up its
QEMU process. Ordinary builds use the [desktop input interface](../api/desktop.md).
Run `smoke --desktop` for the visible pointer and terminal checks.

A worker can use `scene_input_wait()` or `scene_input_wait_until()` with
a monotonic deadline. The wait queue
atomically checks for data or blocks; successful input IRQ enqueue marks the
waiter READY without switching in the handler. Nonblocking pop and the single
consumer restriction remain. `smoke --thread-wait --timeout 15` verifies a
BLOCKED worker waking through keyboard/mouse IRQs; see
[BSP kernel threads](kernel-threads.md).
