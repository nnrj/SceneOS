# Input event interfaces

The current kernel-private API is declared in `scene/input.h`.
Push, pop and pending snapshots each mask BSP interrupts and restore the
original IF. Kernel subscriptions are independent of the primary queue.

- `scene_input_init()` prepares 64 static slots once before input drivers attach.
- `scene_input_capacity()` returns the total number of usable slots.
- `scene_input_reserve(minimum)` rounds up to blocks of 64 in ordinary BSP
  context with IF set. Requests above `SCENE_INPUT_MAX_CAPACITY` (4,096),
  concurrent growth or allocation failure can fail. Failed growth publishes no
  new slots. Queued events and blocked waiters stay valid.
- `scene_input_trim()` restores static capacity in ordinary context only when
  the queue is empty and no growth is underway.
- `scene_input_maintain()` lets bootstrap handle pressure and idle reclamation.
  A reservation does not set a permanent floor.
- `scene_input_push_key(event)` validates and queues a semantic key event. It
  returns false for invalid input or overflow.
- `scene_input_push_pointer(event)` queues motion, absolute positions, scrolling or button changes.
  Reject invalid parameters, empty relative events or queue overflow.
- `scene_input_pop(event)` removes the oldest event and returns false when the
  queue is empty or the destination is null.
- `scene_input_wait(event)` is the blocking alternative for the primary queue,
  usable only in an initialized worker with IF set. It atomically pops or waits
  for an input IRQ wake. Invalid context/null output return false unchanged;
  success returns one raw event. Cancellation returns false.
- `scene_input_wait_until(event, deadline_ns)` follows [thread wait](kernel-threads.md)
  absolute monotonic nanosecond deadlines and results. Only `SCENE_WAIT_SATISFIED`
  consumes an event and writes the output. Deadline 0 can consume buffered
  input. Events arriving after timeout or cancellation remain queued.
- `scene_input_pending()` returns the current queued count.
- `scene_input_dropped()` returns the cumulative primary overflow count.
  `scene_input_event.gap` marks the first primary event accepted after a
  loss. Independent subscriber copies do not carry this mark.

Every accepted event receives a monotonically increasing `sequence`, a type,
and the corresponding payload. A key payload contains a device-independent `scene_key_code`,
modifier bits, `pressed`, and `repeat`. A release has `pressed == false`;
repeat is only meaningful for pressed events. Key codes describe physical key
meaning, not text or Unicode.

With `absolute` clear, `delta_x` and `delta_y` give relative motion to the right
and down. When set, both are positions from 0 to 65535 inclusive. The origin
at the top left is a valid report. Events also carry vertical `wheel_delta` (positive up) and `horizontal_delta` (positive right)
in device detents. The `buttons` and `changed_buttons` masks use bits 0 through 4
for left, right, middle, side and extra. PS/2 ID 0 reports no wheel, ID 3 reports
vertical scrolling and ID 4 supports both axes and all five buttons.
Scaling, acceleration and scrolling policy belong to the consumer.

The PS/2 headers expose initialization and diagnostic received counters.
Applications and future drivers should consume input events rather than PS/2
scan codes or packets. These are pre-stable kernel interfaces and may evolve
together with all in-tree callers.

`scene_ps2_mouse_init()` is boot-only with IF clear; repeat initialization or
enabled interrupts return false. It probes wheels and selects the actual
packet length; unknown IDs or communication failures do not guess a fallback.
`scene_ps2_mouse_has_wheel()` reports ID 3 or 4. `scene_ps2_mouse_has_extra_buttons()`
reports ID 4. Both return false before successful initialization. `scene_ps2_mouse_packets()` counts complete non-overflow
packets, including unqueued no-change packets. `scene_ps2_device_command()` and
`scene_ps2_device_read(device, value)` also require IF clear. Invalid devices,
null read destinations, and timeouts fail; failed reads preserve output. They
are not concurrent runtime transaction APIs. Button snapshots advance even if
the queue drops an event; change masks do not replay missing events.

Bootstrap calls `scene_ps2_keyboard_service()` to advance LED commands.
`scene_ps2_keyboard_leds(mask)` succeeds only for the latest acknowledged state.
Bits 0, 1 and 2 represent Scroll, Num and Caps Lock. Failure leaves output
unchanged. Only IRQ1 reads runtime replies.

## Multiple consumers

- `scene_input_subscribe(mask, capacity)` creates a ring in ordinary BSP context
  with IF set. Use SCENE_INPUT_KEYS, SCENE_INPUT_POINTERS or SCENE_INPUT_ALL.
  Up to eight subscriptions hold 1 to 4,096 events each. Handles are nonzero
  and never reused. Invalid requests, exhaustion and allocation failure return 0.
- `scene_input_read(id, event)` polls the oldest copy. Workers can block with
  `scene_input_read_until(id, event, deadline_ns)` using the same deadline,
  cancellation and output rules as the primary queue. Readers sharing a handle
  compete for copies. Subscribe separately for separate copies. No replay.
- `scene_input_backlog(id, out)` snapshots capacity, pending and dropped.
  `scene_input_unsubscribe(id)` in ordinary BSP context drops unread copies
  and wakes outstanding readers with CANCELLED unless timeout or cancellation
  already won. Stale handles return false or INVALID for the blocking call.
- All copies of an event share a sequence. Filters can leave gaps. Each queue
  independently drops new copies on overflow. Push results and
  `scene_input_dropped()` describe only the primary queue. Sequence advances
  if any queue accepts the event. Kernel subscriptions leave desktop permissions
  unchanged.

## Key-to-text translation

Kernel `scene_text_input_translate(layout, input, text)` maps one press to at
most one `scene_text_event`, copying `source_sequence` and `repeat` and writing
`codepoint`. Releases, control keys, invalid pointers or layouts and missing
symbols return false without changing output. Translation never writes back
to the raw queue. The desktop uses the following shared interfaces.

- `scene/keys.h` defines physical positions and modifiers. Right Alt alone
  sets ALT and ALTGR. Both Alt keys together set only ALT. Ctrl, ordinary Alt
  and unknown modifier bits suppress text.
- `scene_key_symbol(layout, key, modifiers)` in `scene/keymap.h` returns the
  first symbol or zero. Layouts are US, INTL, DE and AR. Latin case uses Shift
  XOR Caps. Use `scene_compose_key` for two-scalar AR keys. B, Shift+B, Shift+G
  and Shift+T return U+0644 followed by U+0627, U+0622, U+0623 and U+0625 respectively.
- Modifier bit 7 (SCENE_KEY_MODIFIER_SUPER) stays set while either Win
  key is down. LEFT_SUPER, RIGHT_SUPER and MENU follow KP_ENTER, preserving
  previous key numbers. PS/2 uses E0 5B, E0 5C and E0 5D. USB uses modifier
  bits 3 and 7 and usage 0x65. A lone Win release toggles Start. Another
  key press, a mouse button or an input gap cancels that pending action.
- Modifier bits 5 and 6 represent Num Lock and Scroll Lock. New key codes follow
  ISO_102. `scene_key_action(key, modifiers)` maps keypad Enter and navigation
  to editing keys and preserves positions in numeric mode. DE uses a decimal
  comma. Other layouts use a period.
- `scene_compose_key(state, key, modifiers, repeat, output)` accepts presses and
  writes zero to two scalars. Initialize layout and a zero accent and provide
  two `uint32_t` slots. Dead keys await the next symbol. Space or a second press
  of the same key commits a literal accent. Unsupported pairs retain both
  symbols. Escape and Backspace cancel. The caller resets state on layout or
  focus changes.
- `scene_text_input_encode_utf8(codepoint, buffer, capacity)` in `scene/utf8.h`
  writes the shortest encoding and returns 1 to 4. Invalid scalars, null buffers
  or insufficient space return zero without writing. No terminator is added.
  U+0000 encodes as a single zero byte.
- `scene_utf8_feed(stream, byte, out)` feeds one byte into a zero-initialized
  decoder and returns zero to two scalars. An invalid prefix produces U+FFFD,
  then the current byte is reconsidered as a leading byte.
  `scene_utf8_finish(stream, out)` produces one U+FFFD for a truncated prefix
  at end of stream. Keep state across reads and provide valid state and two
  output slots.

See [RFC 3629 §3](https://www.rfc-editor.org/rfc/rfc3629#section-3) for the
encoding range. The [desktop](desktop.md) owns layout and focus. Terminal and Files
edit [extended grapheme clusters](https://www.unicode.org/reports/tr29/tr29-45.html).

In `user/include/unicode.h`, `grapheme_step` consumes a scalar and reports a
boundary before it. Start with zero state. `grapheme_next` takes a boundary
and returns the next cluster length. `grapheme_previous` returns the previous
cluster start. `grapheme_ceil` moves a splice position to the first boundary
at or after it. Index in scalars. `unicode_nfc` writes into separate storage
and returns a scalar count. Discard output on SIZE_MAX for invalid scalars or
insufficient decomposition space. See [canonical decomposition, ordering and composition](https://www.unicode.org/reports/tr15/tr15-56.html)
and the [Hangul algorithm](https://www.unicode.org/versions/Unicode16.0.0/core-spec/chapter-3/).

`cells_init` loads BMP widths and the index of `/share/upper.bin`. The
compositor uses `cells_load` to also read bitmaps. The four-byte SG01 magic
precedes a little-endian uint32 count from 1 to 24576. Each little-endian
uint32 index record holds a strictly increasing supplementary scalar in the
upper 31 bits and width minus one in the low bit. The complete index precedes
32-byte slots in the same order. Each has 16 rows of one or two bytes, MSB
first, with trailing zero padding. Validate magic, count, ordering, range and
total length. See [data sources](../../../THIRD_PARTY.md).

`user/include/pinyin.h` is user-space only. After loading cell widths,
`pinyin_init` validates the little-endian PY01 index with a 16-byte header,
16-byte syllable records and 16-bit candidates. It also checks the PW01 magic,
little-endian uint32 record count (1 to 50000) and length of `/share/words.bin`.
Each 32-byte record contains 21 bytes of terminated lowercase spelling, three
increasing syllable offsets in bytes and four little-endian uint16 Han values
with zero padding. Binary searches on each unread prefix filter by explicit
boundaries. There are at most 32 matches, 26 in the current dictionary. Word
and character picks share composition state until the last selection.
`pinyin_key` and `pinyin_click`
return whether the event was consumed. Provide IME_OUTPUT bytes. Nonempty
output indicates one complete commit. `pinyin_cancel` resets composition
and preserves the enabled flag.
