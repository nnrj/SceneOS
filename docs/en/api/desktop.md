# Display, input and window protocol

## Processes and permissions

On ordinary boot `/bin/init` launches `/bin/desktop` from the immutable archive.
The kernel checks init's identity and the archive file object. BSP scheduling
is excluded across process publication and the grant. PIDs are never reused.
A single process consumes global input. Each graphical client has a private
address space and sends drawing commands through [mailboxes](process.md).
Clients have no direct access to the input queue or framebuffer.

`include/scene/abi.h` defines these calls. Only the desktop can use 23–25, 28, 53–55.
Missing permission returns `-EACCES`, an unavailable 32-bit RGB display returns
`-ENOENT`, and invalid user memory returns `-EFAULT`.

| Number | Name | Arguments and result |
| --- | --- | --- |
| 23 | DISPLAY | Write pixel width and height to a `scene_display_mode`. Return 0 |
| 24 | PRESENT | Read a `scene_blit`, copy its rectangle and return 0 |
| 25 | INPUT | Output `scene_event` pointer and absolute monotonic nanosecond deadline. Return 1 for an event, 0 on timeout or `-ECANCELED` on cancellation |
| 26 | TRY_WAIT | Available to all parents with WAIT arguments. Return 0 for a live child or the PID on reap |
| 27 | WINDOW_PARENT | Return the server PID to direct children of the desktop, otherwise `-EACCES` |
| 28 | INPUT_RAW | Output a 56-byte `scene_raw_event`. Same deadline and results as INPUT |
| 53 | PRESENT_SCALED | `scene_blit` pointer, logical width and height. Return 0 after presentation |
| 54 | COMPOSE | `scene_blit` array, count, logical width, logical height. Return 0 after presentation |
| 55 | PROJECT | `scene_plane` array, count, logical width and height. Return 0 after presentation |

INPUT_RAW accepts `SCENE_INPUT_ACCEPT_ABSOLUTE` as its third argument. Flag
bit 3 (`SCENE_RAW_ABSOLUTE`) then marks `dx` and `dy` as framebuffer pixels
from the top left. The desktop applies display scaling and ignores relative speed.
Other option bits return `-EINVAL`. A zero argument and legacy INPUT report
deltas from the last successfully delivered position, initially the screen
centre. See [USB input](usb.md).

Ordinary desktop reads pointers and KEYCODE presses, releases and repeats via
INPUT_RAW. Key positions come from `scene/keys.h`. Flag bits 0 and 1 indicate
press and repeat. Bit 2 (SCENE_RAW_GAP) marks the first primary event
accepted after overflow. Other fields carry the source sequence, cumulative drops at
read time and a reserved zero. INPUT and INPUT_RAW share a single read position
and pending event. Failed output copies retain the original raw event.

`scene_blit.pixels` addresses the first source pixel in user memory. The stride
in pixels is at least the width and at most 4096. The destination rectangle
`x, y, width, height` must be nonempty and wholly on screen. Set `reserved` to
zero. Invalid geometry returns `-EINVAL`. Pixels use 0xAARRGGBB with alpha
already composited by user space. The kernel checks and copies each scanline
in chunks and writes RGB in framebuffer channel order. For rectangles of at
least 65536 pixels it partitions rows among [preemptible workers](kernel-threads.md).
The BSP covers failed submissions and joins all workers before returning. A source fault may leave other rows visible.
Presentation has no frame atomicity guarantee.

With [virtio-gpu 2D](../development/virtio-gpu.md), PRESENT waits for rectangle
transfer and flush after the row workers finish. Device failure triggers one
reset and a full transfer. Failed recovery returns `-EIO` and revokes output.
Later display and input calls return `-ENOENT`. After the desktop exits,
`init` attempts a [serial recovery session](storage.md). Applications get
no device or DMA access.

PRESENT_SCALED takes a rectangle in logical coordinates. The two nonzero logical
extents must fit within DISPLAY. Set arguments 4–6 to zero. The source starts
at the rectangle's first pixel. Invalid dimensions or a nonzero reserved field
return `-EINVAL`. For each physical pixel p the source index on that axis is
`floor(p * logical / physical)`. On VirGL, both calls wait for off-screen drawing
and readback. PRESENT uses the physical extents. If one recovery attempt fails,
PRESENT retries the copy on VGA and PRESENT_SCALED returns `-ENODEV`.
The same error indicates no active renderer. On `-ENODEV` or an older kernel's
`-ENOSYS`, resample the same rectangle in user space and retry via PRESENT.
The display and input grants survive renderer loss.

With six zeros COMPOSE returns the current limit (`SCENE_LAYER_MAX`, 12) or
`-ENODEV` if there is no active renderer. The desktop submits 1–12 rectangles
back to front and sets arguments 5–6 to zero. All use the same logical canvas.
Each source has its own stride under the PRESENT_SCALED rules.
The first rectangle replaces its entire destination. It defines the
damaged region and its alpha is ignored for RGB output. Each subsequent rectangle
must fit inside the first. Supply straight alpha in the high byte of 0xAARRGGBB.
The GPU blends each RGB channel with source alpha and one minus source alpha.

The kernel snapshots the descriptors and validates the whole list before drawing.
Keep the source pixels stable through return. Bad counts, bounds, strides or
reserved fields return `-EINVAL`. Unmapped memory returns `-EFAULT`.
No layer is copied to VGA until the entire batch and sampled readback pass.
On `-ENODEV` or `-ENOSYS`, rebuild the scene in software. COMPOSE never accepts
device handles or commands.

PROJECT is also exclusive to the desktop. Six zeros query the current projection
limit. If depth is unavailable, the first depth check fails or the renderer is
lost, expect `-ENODEV` and query COMPOSE again. Submit 3–12 descriptors of 56
bytes each, with arguments 5–6 zero. Start with an opaque full-canvas base and
end with a pointer rectangle using COMPOSE blending. Both use zero geometry
fields. Middle entries are opaque textured upright planes. Each image has zero
x and y, with dimensions bounded by the canvas. COMPOSE source, stride, error
and lifetime rules apply.

Each plane holds a `scene_blit image`, signed 32-bit left, right, top, bottom and
unsigned 32-bit left_depth and right_depth. Depth d must be in [768, 8192].
Each vertical edge projects to (x/d, y/d) using its own depth. Top left is
(−1, −1) and bottom right is (1, 1). Each projected component must have
magnitude at most 15/16. Require left < right, top < bottom and strictly
increasing projected x. Sampling uses perspective correction. The smaller
depth wins with the first draw retained at equal quantized depth. Callers
cannot upload shaders or access the depth buffer.

A deadline of zero polls INPUT. `UINT64_MAX` waits indefinitely. Keys carry
a printable US code point, an editing action or Ctrl+C or Ctrl+D, along with
modifiers. The 32-byte event uses a union for key and pointer `horizontal`.
Pointer events carry motion, positive-up `wheel`, positive-right `horizontal`,
five button bits and transitions.
Failed output copies preserve the pending event. Drivers and IRQs publish
[raw input](input-events.md). The desktop owns pointer position, hit testing,
focus and event routing.

## User-space windows

`user/include/window.h` defines a 124-byte `window_packet`. Each client owns
one window. The desktop reserves a slot for each direct child it starts and
checks the kernel-supplied sender PID and packet length.
`window_register(width, height, flags)` discovers the desktop with WINDOW_PARENT,
sends REGISTER (10) and waits for REGISTERED (11) within one five-second
deadline. Register before drawing or launching helpers. Missing permission
returns `-EACCES`. Transport errors and timeouts return `-EIO`.

- Set x to protocol version 1 and key to the requested flags. Logical dimensions
  range from 192×64 to the desktop width minus 4 and height minus 102.
  Fixed clients set y and color to zero. Resizable clients use
  `window_register_min(width, height, flags, min_width, min_height)` with
  WINDOW_RESIZABLE (64) in flags. The minimum width in y and height in color
  must fit the initial client. Legacy OPEN rejects this flag.
- The reply contains the version in x and the allocated dimensions. The wrapper
  negates key, zero for success or a positive errno. EINVAL covers geometry,
  flags and version, EBUSY duplicate requests and ENOMEM allocation failure.
  Legacy OPEN (1) still selects original sizes for the two initial apps without a reply.
- FILL, TEXT and COMMIT (2–4) require allocation. The first commit makes the
  window visible and ready for input.

Coordinates are local and
drawing is clipped to the client area. TEXT accepts up to 95 UTF-8 bytes at
scales 1 through 8. One cell advances by 6 times the scale and occupies
8 times the scale vertically. Wide glyphs take two cells. Outline coverage
modulates the foreground alpha. Bitmap fallback keeps the same cell widths.
Drawing goes to staging buffers. COMMIT publishes changed
rows to the compositor. A separate pointer overlay restores its previous
region from the underlying layers or software image. Moving, switching or closing windows triggers
recomposition. The screen and wallpaper cache use separate
[anonymous allocations](process.md) under the same 32 MiB process limit.
If caches do not fit, the desktop paints the background and composites in software. Each window has a separate allocation
for its front and staging pixels, released on launch failure or client
collection. Clients have no direct access. With VirGL the desktop caches an additional
decorated surface per visible window. Client commits update only committed rows.
Focus, theme, caption feedback and overflow changes rebuild the affected decoration. These caches
can be discarded under memory pressure. Input and hit testing use the same
stacking order regardless of the rendering path.

The desktop routes KEY by focus. By default left presses produce a client CLICK or begin a title drag.
Minimize and close take effect on release over the original button and process.
Release outside, Esc or an input gap cancels the press. Off-drag wheel and non-left button changes produce WINDOW_POINTER
for the client under the cursor without switching focus. Its pointer payload
shares the text storage and contains wheel, horizontal, buttons and changed.
Counter increments on up/right or extra press and decrements on down/left or
side press, wrapping at 10,000. CLOSE requests exit. Each 64-entry queue
reserves one record each for WINDOW_INPUT_LOST (12) and CLOSE. Queue overflow
or typing before readiness pauses the client and delivers an ordered loss
notification. A primary gap cancels dragging, menus and composition, discards
the marked event and pauses the focused client. Terminal discards its unsent
edit and Calculator resets the expression. Press Esc at the title bar warning
to resume. The desktop consumes this key. It uses nonblocking sends,
nonblocking child collection and short input deadlines to avoid waiting on a
blocked client. Terminal closes input, drains output and reaps the shell before
exiting. The taskbar can launch a fresh instance after collection.

The desktop supports 640×480 through 1920×1080, using the top left on larger
screens. The default is 1024×768. Eight slots include starting and exiting
clients. Start, Win, Ctrl+Esc or F1 opens another instance. Alt+F4 closes the active
window. Clicking its taskbar button minimizes it. Click again to restore.
The catalogue lives in `user/desktop/windows.c`.

Start, menu items and task buttons show hover and press feedback. Release
over the original target to accept. Task targets also check the PID.
Shift-click or Win+Shift+number requests a new instance. Settings stays
single-instance. Win+number follows taskbar order. Win+D or the far-right
strip hides and restores only previously visible windows in stacking order.
Activating a single client clears this restore set.

For resizable windows Win+Left/Right snaps to a side, Win+Up maximizes and
Win+Down restores or minimizes. Drag a title to a side or the top edge to
preview, then release to apply. Repeated snaps and maximization retain the
original normal bounds. Snapped windows follow the work area on DPI changes.
The minimum width takes priority if half the screen is too narrow, so sides
can overlap. Fixed clients still support minimizing.

Alt+Tab snapshots the most recent windows and their owners, including minimized
windows. Hold left Alt, press Tab or Shift+Tab to advance or reverse, then release
Alt to activate. Win+Tab, Ctrl+Alt+Tab or F7 keeps the picker open. Arrows and the wheel
move the selection. Enter or a click accepts it. Esc, input loss or a stale
owner cancels it. Right Alt remains AltGr. F6 keeps its separate spatial preview.
Outside menus and composition, plain Tab reaches the client as WINDOW_KEY with
`key=9` and modifiers in `x`. Calculator and Settings support focus in both directions.

### Resizable windows

- The work area stops above the taskbar. Dragging a border or corner previews
  the outline until release. Maximize preserves a separate restore rectangle.
  Alt+Space, a title right-click or a click on the app icon opens a window menu.
  Fixed clients disable sizing commands. Focus changes, input gaps and exit
  dismiss the menu and pending commands.
- The desktop checks event space and double buffering first. On failure the
  original size remains. Reuse sufficient storage or allocate a replacement,
  keep the overlapping committed pixels and discard unfinished drawing.
- WINDOW_RESIZE (27) carries the new logical width, height and a nonzero
  serial in key. Update layout and call `window_resize_ack` before drawing.
  WINDOW_RESIZE_ACK (28) echoes these three fields. The desktop ignores drawing
  and commits until the PID, latest serial and dimensions match. Repaint and
  commit a complete frame. Close, settings and clipboard traffic still works.
  Successive changes can produce several notifications.

## Application search and task previews

`start.c` matches case-insensitive English substrings within the catalog.
Search accepts up to 19 printable ASCII characters with a US key-position
fallback for non-Latin layouts. Filtering resets selection. Pointer capture
tracks the application ID. Enter and clicks can only invoke a catalog entry.
Queries are independent of client text, shell commands, paths and IME preedit.

`launcher.c` checks the slot and process identity. Win+T previews immediately
and pointer hover waits 450 ms. Both task previews and Alt+Tab read only
committed client pixels. Client exit, slot reuse, input gaps, switching and
review overlays invalidate stale targets. Task menus can target background
windows. By default close sends `WINDOW_CLOSE`. A ready client registered
with WINDOW_DOCUMENT (2048) is restored and activated on close from the caption,
taskbar, system menu or Alt+F4. WINDOW_CLOSE_REQUEST (36) follows earlier edits
in the input queue. The client can exit, prompt or stay open. It coalesces
repeated requests. After an input gap, recover with Esc and retry. Ctrl+S
without pending composition sends this client a non-repeating WINDOW_KEY with
key WINDOW_SAVE (19).

`user/include/dialog.h` provides a Save, Discard and Cancel prompt on canvases
at least 520 by 180. Clear previous captures and suspend underlying controls
while open, then repaint. Cancel has initial focus.

## Desktop icons

The desktop owns shortcuts and reuses the application catalog, launcher and
Settings singleton. Icons paint at native resolution in the background cache
and hit-test in logical units behind every window. The panel carries drag
previews. There are no new window messages, layers or syscalls. Activation,
input loss and DPI changes cancel capture.

`/data/ICONS.CFG` is 24 bytes. ASCII `SCICON01` precedes five zero-based
column/row byte pairs for Terminal, Counter, Calculator, Files and Settings.
Offsets 18 and 19 hold the hidden flag and a reserved zero. The final four
bytes are little-endian FNV-1a over the first 20 bytes. Cells measure 120×94
logical pixels from (8, 8). Reject duplicates, out-of-range positions, bad
lengths or checksums. Explicit saves compare the original bytes and guard the
volume revision. Publish a private `ICONS.TMP` on first save and issue one
fixed-size write for updates. The `SCENE.CFG` format is unchanged.

## Scale, themes and settings

Client sizes, drawing commands and pointer events use logical pixels. Divide
each physical extent by the scale factor and round down. At least 640×480 and
all fixed sizes or client minima with borders must fit. Desktop, layers, clients and pointer
are drawn on physical pixel grids. Round half-open edges up relative to each
origin and invert the same transform for clicks. The last screen cell absorbs
any remainder. Keep the pointer hotspot at the physical sample. Speed applies
only to relative motion with fractional carry.

At 125% and 150% regular single-cell outlines rasterize at 15×20 and 18×24.
Changing scale cancels drags, clamps windows and discards decoration caches.
Check queues and prepare storage before installing any changes. EBUSY or
ENOMEM preserves settings and content. Maximized windows fill the new work
area. Resizable clients receive RESIZE. Fixed clients transfer committed and
staged images separately. Themed clients repaint on notification. Legacy
clients keep the transferred image until they draw again at the new scale.

- WINDOW_THEMED (32) opts into the current theme in REGISTERED.color and
  WINDOW_THEME (21) updates in key, day 0 or night 1. The latest theme is
  synchronized when queue space is available, even for a scale-only change.
  Redraw and commit on every notification.
  Clients without this flag keep their own colors.
- Only the desktop-launched Settings process receives state and may submit
  changes. Requests require a ready, focused, visible window with working input.
  WINDOW_SETTINGS_GET (22) refreshes state. SET (23) and SAVE (24) carry the
  current nonzero version in x. The start of text holds five little-endian
  uint32 values for theme, scale percentage (100/125/150), layout (1/2/3/4 for US/INTL/DE/AR),
  Pinyin (0/1) and pointer speed percentage (50/100/150). Other header fields
  are zero. A stale version returns EAGAIN.
- The first commit, a change or a request triggers WINDOW_SETTINGS_STATE (25).
  x and text have the same format, width gives maximum scale, key is zero or a
  positive errno and color indicates agreement with the last verified record.
  With WINDOW_DOCUMENT, height reports the request operation, zero for an
  unsolicited update. Settings sends one request at a time and merges changes
  from F8 and F9 into unedited rows.
  SET applies to this session. SAVE applies first and keeps the session change
  even if persistence fails.

`/data/SCENE.CFG` holds exactly 32 bytes. Eight bytes of `SCENEUI1` precede
the same 20-byte payload and a little-endian 32-bit FNV-1a over the first 28
bytes. Startup performs a stable read and falls back to defaults for invalid
records. The first save creates `SCENE.TMP` exclusively and publishes without
replacement. Updates compare the old record, [open at the same revision](storage.md)
and use one journaled write without truncating. Reject conflicts, malformed
records and occupied staging names. Abnormal exit may leave a staging file.

## File list scrolling

The vertical control in `user/include/scrollbar.h` uses WINDOW_CONTROL events.
Pass a track rectangle, total and visible item counts and the first index.
The proportional thumb has a minimum height of 24 logical pixels or the track
height if smaller. It supports live dragging and cancellation. Track paging
requires release on the same side. Exclude the track from the file drag area.

Files keeps an absolute selection index. It finds the end with LIST_EX and
retains six visible entries and the selection. Scrolling reuses overlapping
rows and checks volume revision before and after reading. Failure leaves the
view intact until explicit F5 refresh. WINDOW_COMMIT stays at 124 bytes.

## File and navigation keys

KEY retains the existing editing actions. Page Up, Page Down, F2 and F5
produce `SCENE_SPECIAL_PAGE_UP`, `SCENE_SPECIAL_PAGE_DOWN`,
`SCENE_SPECIAL_RENAME` and `SCENE_SPECIAL_REFRESH`. Values are outside the
Unicode scalar range and can be ignored by older clients. Files accepts
composed text and edits UTF-8 at grapheme boundaries.
See the [file manager](../development/user-programs.md).

## Session clipboard

KEY carries the modifier mask in x. Ctrl+A uses key 1. Subscribe with
WINDOW_CLIPBOARD (bit 1). See [shortcuts](../development/user-programs.md).

- REGISTER with WINDOW_CONTROLS (512) for button tracking. It excludes
  WINDOW_SELECTABLE. Combining it with WINDOW_DRAG_SOURCE requires
  WINDOW_ITEM_VIEW. Other clients keep their old click path. WINDOW_CONTROL (34) key is move 1, down 2, up 3 or cancel 4.
  Positions are logical client pixels, both UINT32_MAX outside the client.
  Only the hit client receives hover. A press captures its PID until release
  or cancellation by focus change, keyboard input, input loss or a DPI change.
  Only consecutive moves coalesce. Optional motion yields queue space to release.
- `user/include/buttons.h` uses the same half-open bounds to draw and test
  a control. Resolve enabled targets to zero-based indices and empty or
  disabled areas to -1. Only a release on the original button activates it.
  Tab and Shift+Tab wrap within the group. Settings tabs by row and uses
  arrows to skip unavailable options.
- WINDOW_ITEM_VIEW (1024) requires both WINDOW_DRAG_SOURCE and WINDOW_CONTROLS.
  Publish a list rectangle with the frame via `window_commit_items`, using
  logical x, y, width and height of WINDOW_COMMIT. An empty, out-of-bounds
  or plain commit clears the rectangle. Inside, WINDOW_CLICK width is 1 or 2.
  A second press within 500 ms of release on the same PID and within four
  pixels of the first press on each axis skips drag arming. Check the same
  row in the client too. Outside the list use regular button capture.
  Ctrl+L or Alt+D sends WINDOW_LOCATION (12) in WINDOW_KEY. Ctrl+Shift+N
  sends WINDOW_NEW_FOLDER (14). Alt arrows and Enter retain modifier bits in x.
- The last argument to `window_commit_items` is a `struct window_context` in
  the existing 96-byte union. Bits 0, 1 and 2 in flags indicate list, editing
  and writable directory. list_height includes blank space. selected_y lies
  inside the selected row or is UINT32_MAX when it has scrolled out of view.
  In that case the keyboard row target and follow-up command carry y=UINT32_MAX.
  Reveal and recheck the original selection before acting. field_x/y/width/height
  describe the edit region.
  The desktop validates bounds and binds a fixed popup to the focused PID.
  WINDOW_CONTEXT (35) first targets a row (1), background (2) or field (3).
  Follow-up commands are open (4), rename (5), confirm deletion (6),
  properties (7), new folder (8) and refresh (9). Check the original row y
  again. Copy and paste always use desktop-initiated clipboard transactions.
- After layout, `run_map_item` maps visual half-cells to logical gaps using
  the resolved direction. Pass the same logical pixel advance to `run_hit_gap`.
  Files uses UTF-8 byte offsets and Terminal uses scalar or grapheme indices.
  Optional `text_run.selection_ink` changes the foreground of selected items.
  Zero keeps the original text color.
- Request WINDOW_ZOOMABLE (256) at REGISTER. WINDOW_ZOOM (33) key 0 resets,
  1 zooms in and 2 zooms out. Ctrl with =, minus or 0 (including keypad
  equivalents) targets focus. Ctrl+wheel targets the client under the pointer.
  Alt and AltGr combinations and clients without this flag keep existing routing.
- WINDOW_TEXT_SIZE (31) takes an even logical height from 14 to 28 in width.
  WINDOW_GLYPH_SIZE (32) stores it in height shifted left eight bits. Only the
  two join flags are allowed in the low byte. Advance is floor(3 × height / 4).
  Line spacing is height + 4. Each edge rounds separately in client space.
  Invalid sizes are discarded. A zero `text_run.font_height` uses the old
  16 px TEXT and GLYPH path. Packet size stays at 124 bytes.
- WINDOW_SELECTABLE (128) requires WINDOW_CLIPBOARD and excludes WINDOW_DRAG_SOURCE.
  Left-button tracking uses WINDOW_SELECT (29). key is 1 for press, 2 for motion,
  3 for release or 4 for cancel. Logical x and y are clipped to the client.
  On press, width counts consecutive clicks from 1 to 3. Capture follows the
  original PID and coalesces adjacent moves. Focus changes or input gaps cancel it.
  Terminal uses painted grapheme positions and direction. Copy preserves logical
  order, replacing explicit line breaks with spaces.
- A copy gesture sends WINDOW_COPY (13) to the focused window with a nonzero
  token in key. An explicit copy clears the old value. For selectable clients
  or those with both WINDOW_ITEM_VIEW and WINDOW_PASTE_FILE, Ctrl+C sets
  x to 1 for conditional copy. To clear an unselected terminal edit or a
  Files name field while retaining the clipboard, reply with
  WINDOW_COPY_SKIP (30) and the same key before sending any data to retain the
  old clipboard. Other copy requests use x equal to zero. Reply with `clipboard_reply`
  using WINDOW_CLIPBOARD_DATA (14). Empty content declines the request.
  The desktop checks sender PID, token and a two-second deadline. There is
  no client-initiated read.
- Replies and WINDOW_PASTE (15) use the same fragments. key holds the token,
  width the total byte count, x the sequential byte offset starting at zero
  and height the fragment length. y and color are zero. Each fragment except
  the last holds 96 bytes in text without a required terminator. Reassembly
  accepts a single UTF-8 line of up to 4095 bytes, excluding C0, DEL, C1 and U+FFFD.
- `transfer_append` returns 0 for pending, 1 for complete or −1 for invalid.
  The desktop checks capacity for the entire paste before enqueueing. A full
  queue triggers ordered input loss. A paste during copy holds later keys
  while IPC continues. Delivery rechecks PID and focus. Copy failure cancels
  an edit awaiting that transfer.

## File drag and drop

- WINDOW_DRAG_SOURCE (4) offers paths. WINDOW_DROP_TARGET (8) receives mouse
  drops. WINDOW_PASTE_FILE (16) with WINDOW_CLIPBOARD receives versioned paths.
- Left press still sends CLICK. After five pixels along either axis the desktop
  sends WINDOW_DRAG_REQUEST (16) to the focused source with press coordinates
  in x and y and a token in key. Use `drag_reply` for WINDOW_DRAG_DATA (17)
  within two seconds. A file copy request uses WINDOW_FILE_DATA (20) instead.
  Both reuse text fragments with mount revision high and low halves in y
  and color on each fragment. Absolute paths hold up to 1023 UTF-8 bytes.
- Release hit-tests the topmost visible window and checks both PIDs. It cannot
  reach an obscured client. WINDOW_DROP (18) carries local coordinates in x
  and y, revision halves in width and height and the token in key. Consecutive
  WINDOW_DROP_DATA (19) packets use paste format with the same token. File
  clipboard delivery uses UINT32_MAX for both coordinates. Plain clipboard
  clients receive the path as text.
- Use the path only once `drop_receive` returns 1. Files checks the revision
  before review and uses [guarded operations and tracked staging](storage.md)
  upon confirmation. Terminal inserts a word. The shell resolves it on Enter.

## Composed text

REGISTER or legacy OPEN key bit 0 (WINDOW_ACCEPT_TEXT) opts into text.
Other clients retain ordinary keys. The desktop consumes confirmation keys
and sends the focused client a single WINDOW_INSERT (9). text carries up to
96 UTF-8 bytes including the terminator. Pinyin commits at most 84 payload
bytes. The code point panel commits one scalar. Terminal validates a full
record before replacing the selection, rejecting truncation, U+FFFD, controls
and overflow. Cursor, wrapping and rendering share `shape_cluster`. Arabic
lam-alef keys send two ordinary letters in a single WINDOW_INSERT.
`run_add` collects up to 48 graphemes in Files or 192 in Terminal. `run_flush` lays out a visible row
before splitting messages. One logical selection can span several highlights.
`run_caret` returns the column for a logical gap. TEXT carries whole graphemes.
WINDOW_GLYPH (26) paints Arabic forms at x,y. width is one or two cells.
The two low bits of height request connections to the right and left.
key counts 1–23 little-endian uint32 values in text. The first is a glyph
code followed by nonspacing marks or joining controls. Only lam-alef can
span two cells. A zero first code overlays marks on the right cell.
The server checks the fields before drawing and clips to client bounds.
Clusters above 23 scalars or 32 cells show a one-cell replacement and retain
their original bytes. Failed insertion or input over
4095 bytes displays a warning and blocks submission until Esc or Ctrl+C
clears the line.
See [build and run](../development/build-and-run.md) for screen checks.
