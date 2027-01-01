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

The primary queue serves the authorized desktop. BSP [kernel subscriptions](../api/input-events.md)
select keys, pointers or both. IRQs copy once to each matching ring and notify
and account independently. Subscribe allocates in ordinary context before
publication with IF clear. Queue addresses are stable. Wait predicates check
the handle with IF clear to avoid reading a reused slot after closure.
The desktop consumes the primary queue via INPUT_RAW and routes by focus.
Publishers still rely on interrupt serialization on the BSP.

`smoke --thread-wait` compares seven event IDs across two workers. Two slow
readers exercise filtering and overflow. Other checks cover close before and
after notification, reuse, timeout, exhaustion rollback, delivery under
primary overflow and memory recovery. `--thread-preempt` checks matching key
press and release on the primary queue and a keyboard subscription with a
CPU-bound peer.

The i8042 driver disables the first port while configuring it, flushes stale
output, enables first-port interrupts and translation, enables scanning, then
attaches IRQ1 through the core IRQ registry. Its bounded polling loops fail
initialization instead of hanging forever. The interrupt handler drains up to
16 keyboard bytes, ignores auxiliary-device data, decodes common Set 1 and
extended keys, tracks left/right modifiers and Caps Lock, and publishes key
press, release, and repeat events.

Key events carry positions and a modifier snapshot. Right Alt has an AltGr flag.
The ISO extra key has its own code. `common/text` provides stateless symbol lookup
and an optional composition state. Default US retains the original behavior.
F8 or a click on the layout button cycles US, INTL, DE and AR. INTL uses apostrophe,
double quote, grave, tilde and circumflex as dead keys. DE maps QWERTZ, umlauts
and an AltGr layer. INTL apostrophe followed by E yields é. German right Alt
plus E yields €. The taskbar shows the pending accent. Changes in focus, layout
or drop count clear it. The key tables define the exact mappings. See
[German](https://learn.microsoft.com/en-us/globalization/keyboards/kbdgr) and
[US International](https://learn.microsoft.com/en-us/globalization/keyboards/kbdusx).

Kernel callers can use `scene_text_input_translate` to query a symbol with
its source sequence and repeat flag. Ordinary desktop receives INPUT_RAW and
composes in user space before routing by focus. Terminal edits graphemes
and uses [UTF-8](https://www.rfc-editor.org/rfc/rfc3629) for pipes and windows.
A streaming decoder carries prefixes across reads and replaces malformed or
truncated input. The desktop selects outlines when available.
Other text uses read-only tables with 57,086 BMP bitmaps and 19,572 printing
glyphs from planes 1–3. Missing supplementary characters occupy one cell and
display a box. Terminal retains grapheme state across pipe reads and wraps
clusters as a unit. Files edits, clips and paginates at the same boundaries.
Rendering uses an NFC copy and overlays remaining nonspacing marks. Clusters
above 23 scalars or 32 cells display a replacement while retaining boundaries
and original bytes. Joined pictographs use separate bitmaps.

### Desktop glyphs and greyscale coverage

`user/graphics/outline.c` loads 22,348 outlines from read-only
`/share/fonts/outline.bin`, including Latin, common Han and kana. SOF1
uses little-endian point indices. Equal offsets select the fallback. Each point
uses seven bits per coordinate and two flags for quadratic controls and contour
ends. The compositor rasterizes at the target cell size with eight subrows per
pixel and nonzero winding. Only coverage is cached, so themes, selections and
transparent layers can reuse a glyph. Supplementary planes and joined Arabic
continue to use the bitmap path.

Run `python tools/text_assets.py` for offline integrity checks and
`python tools/outline_check.py` for contour boundaries and mixed greyscale
samples. Ordinary `smoke --desktop` and `--phrases` compare QEMU pixels to an
independent host evaluation of the curves. Inspect sizes, edges, spacing and
caret position in `desktop-pinyin.png` and `desktop-phrases.png`.
See [third-party notes](../../../THIRD_PARTY.md#desktop-outlines) for
conversion and licenses.

### Bidirectional text and Arabic joining

AR uses the [base and Shift positions of Arabic 101](https://kbdlayout.info/KBDA1/overview%2Btext).
Type `echo ` in US, press F8 three times and type S, B, L for سلام.
B inserts two ordinary letters, each individually editable. Clients without
text input keep US shortcuts. Settings can select and save AR.

`bidi_resolve` implements [UAX #9](https://www.unicode.org/reports/tr9/) for
one single-line paragraph with automatic or fixed direction, up to 192 scalars.
Terminal and Files use the first scalar of each grapheme as its directional
representative per visible row. Navigation and deletion follow logical clusters.
Terminal, paths and editors use an LTR base. Preview follows the first strong
direction per row. Direction controls retain visible named boxes and count as
neutral for layout. At a direction change the caret follows the start of the
next logical cluster, or the end of the previous one at line end.

Following [Unicode 16 chapter 9](https://www.unicode.org/versions/Unicode16.0.0/core-spec/chapter-9/),
76 letters with bitmap forms use contextual joining. Transparent marks, ZWJ,
ZWNJ and four common two-cell lam-alef ligatures are supported. Pipes, clipboard
and files retain original bytes. This fixed-cell layout resolves rows separately.
Cross-wrap paragraphs, joining in other scripts and advanced font positioning
remain limited.

### Code point input

Ctrl+Shift+U clears pending accents or Pinyin and retains the selected mode.
Use US physical positions or keypad digits to type hexadecimal values. Use
Backspace to edit, Esc to cancel, Enter, Space or the preview button to insert.
Reject overlong input, non-hex digits, surrogates, values above U+10FFFF,
C0/C1, DEL and the decoder sentinel U+FFFD. Changing focus, layout or Pinyin
mode, clicking outside the panel or losing input cancels composition.
See the [input API](../api/input-events.md).

### Offline Pinyin

In Terminal type `echo ` including the space, press F9, type `nihao`, press
Space twice to select 你好, then Enter to execute. F9, Ctrl+Space and the
Pinyin taskbar button toggle PIN mode. Use US positions, lowercase letters
without tones and v for ü. Apostrophe forces a syllable boundary as in
`xi'an`. The limit is 28 letters and separators. Complete segmentations favor
fewer syllables, then the longest first match. For unfinished text the first
longest available syllable remains selectable. Single characters are ranked by reading
frequency and source.

The upper row matches prefixes against 48,068 words of two to four characters.
Longer spellings come first, then higher frequency for the same spelling.
Apostrophes must match syllable boundaries. Blue fills the entire spelling,
dark blue leaves more letters. Pick with 6–8 or left-click. Page Up, Page Down
and the upper arrows browse words independently. Type `nihaoshijie`, press
6 for 你好, then 6 for 世界. Mix words with single characters as needed.
The ranking is fixed and all lookups are offline.

The lower row has five single characters per page. Space picks the first. Use 1 to 5 or left-click
to select, minus/equal, arrows or the two page controls to navigate. Backspace
undoes one whole word or single character selection before deleting letters. Enter commits selected characters
and the remaining literal spelling. Esc cancels. Changing focus, clicking
outside the panel, changing layouts or seeing a drop cancels composition.
Terminal edits only after a complete commit. Counter still receives ordinary
keys. See [third-party data](../../../THIRD_PARTY.md).

### Special sequences and keyboard LEDs

The decoder keeps [Set 1 prefixes](https://wiki.osdev.org/PS/2_Keyboard)
across IRQs. The six-byte Pause sequence emits a press and synthetic release
without changing Ctrl or Num Lock. A mismatch reconsiders the current byte.
Print Screen ignores fake Shift codes and preserves physical modifiers.
Keypad positions stay distinct. Num Lock XOR Shift selects digits or navigation.
`--desktop` checks typing 10 and inserting a digit after moving left.

Caps, Num and Scroll Lock change logical state only on an initial press.
Bootstrap attempts one byte per pass and defers if the controller is busy.
IRQ1 acknowledges command 0xED and then its frozen three-bit mask. Ordinary
keys continue to decode in between. Changes follow the second ACK. RESEND
retries only the current byte with three sends maximum. A ten-PIT-tick
phase timeout or exhausted retries stops LED updates while decoding continues.
See [QEMU PS/2 devices](https://github.com/qemu/qemu/blob/master/hw/input/ps2.c).
Hot-plug recovery and multiple keyboards remain pending.

The shared controller enables both i8042 ports and verifies response origin.
Command/data polling is limited to boot initialization with IF clear; calls
with IF set fail instead of racing IRQ readers. Manually clearing IF does not
make this a supported runtime transaction API. Boot polling still discards stale
output from the other port; concurrent transactions and hot-plug recovery are
not provided.

The mouse restores defaults with streaming disabled, probes IntelliMouse with
sample rates 200, 100, 80 and queries its ID. On ID 3, ordinary boot sends
200, 200, 80 and queries again. The last ID determines length. ID 0 selects
three bytes and IDs 3 and 4 select four. The sequence and fields follow
[Microsoft's PS/2 protocol description](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/keyboard-and-mouse-hid-client-drivers#activating-buttons-4-5-and-wheel-on-ps2-mice).
Every command/argument needs an ACK; the controller retains up to three RESEND
attempts. Unknown IDs, timeouts, and command errors fail initialization without
guessing packet length. Streaming starts after protocol selection and IRQ12
registration.

A separate decoder retains partial packets across IRQs, checks the tag only at
packet start, and rejects overflow packets without changing prior button state.
X/Y use the header sign and data byte as a nine-bit value, with Y converted to
positive-down. ID 3 uses a signed eight-bit wheel value. In an ordinary ID 4
packet the low nibble carries signed vertical motion and bits 4 and 5 carry
side buttons. High bits 01 and 10 indicate signed six-bit horizontal and
vertical motion respectively. They preserve the previous side-button state.
High bits 11 reject the reserved packet. Up and right give positive detents.
A side-button transition coincident with horizontal scrolling may have to wait
until the next ordinary snapshot. See the [QEMU PS/2 device](https://github.com/qemu/qemu/blob/master/hw/input/ps2.c)
and [Linux Explorer decoder](https://github.com/torvalds/linux/blob/master/drivers/input/mouse/psmouse-base.c).

No-change packets count as received but are not queued. A full queue still
advances device button state. Consumers should account for the drop counter.
[USB tablets](usb.md) provide absolute coordinates. Full recovery after lost PS/2 bytes remains pending.

Use `python tools/scenectl.py smoke --keyboard --timeout 15` to inject A,
Pause, Print Screen, three lock keys and keypad events over QMP. Checks cover
IRQ1 delivery, press and release, modifiers, symbols and virtual device LED
acknowledgements. Additional checks exercise partial prefixes, repeated makes,
ACK between extended bytes, busy controller, retries and timeout.

Use `python tools/scenectl.py smoke --mouse --timeout 10` to inject relative
motion and prove the second controller port, IRQ12 route, packet decoder, and
pointer-event path.

The following commands exercise five buttons, the wheel and three-byte compatibility.

```powershell
python tools/scenectl.py smoke --mouse-explorer --timeout 15
python tools/scenectl.py smoke --mouse-wheel --timeout 15
python tools/scenectl.py smoke --mouse-wheel --pic --timeout 15
python tools/scenectl.py smoke --mouse-basic --timeout 15
python tools/scenectl.py smoke --mouse-basic --pic --timeout 15
python tools/scenectl.py smoke --preset release --mouse-wheel --timeout 15
```

All three tests cover failure at every negotiation step, fallback, unknown IDs,
nine-bit X/Y and all fourth-byte values, five-button transitions, partial packets
and overflow. Readiness markers gate motion and three-button transitions. Basic
mode requires seven events. `--mouse-wheel` stops at ID 3 and checks both scroll
directions for nine events. `--mouse-explorer` uses default probing, requires
ID 4 and adds two side buttons and both horizontal directions while held through
[QMP](https://github.com/qemu/qemu/blob/master/qapi/ui.json), totaling 15 events.
Each test checks exact fields and no loss. HMP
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
surrogates and short buffers. All scalar values round-trip. Tests also cover
malformed prefixes, dead keys and AltGr. The runner injects 16 key groups through
[QEMU Monitor](https://www.qemu.org/docs/master/system/monitor.html), including
right Alt, left/right Shift, Caps toggles, Ctrl/Alt chords, space, Enter, Backspace, and an
extended arrow key. Each group must finish all presses/releases before the
guest emits the next readiness marker. The runner matches whole serial lines
before sending each command, so steps 1 and 10 cannot be confused.

Success requires `aAAa!b Z`, exactly eight text events, correct source sequences,
ordered raw events, and no queue loss. IRQ/device drivers still publish only
raw events; the test consumes them and calls the translator. Missing markers,
kernel faults, early process exit, or timeout fail the test and clean up its
QEMU process. Ordinary builds use the [desktop input interface](../api/desktop.md).
Run `smoke --desktop` to check the pointer, layout switcher, accent editing,
pipe round trips, German `zyü€`, Pinyin paging, undo, keyboard and mouse
selection, Chinese editing and echo, cancellation and focus isolation.
`--programs` traverses every installed candidate and checks the length limit,
ü spelling and literal commits.

A worker can use `scene_input_wait()` or `scene_input_wait_until()` with
a monotonic deadline. The wait queue
atomically checks for data or blocks; successful input IRQ enqueue marks the
waiter READY without switching in the handler.
`smoke --thread-wait --timeout 15` verifies a
BLOCKED worker waking through keyboard/mouse IRQs; see
[BSP kernel threads](kernel-threads.md).
