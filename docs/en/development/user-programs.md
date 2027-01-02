# Boot filesystem and ELF64 programs

## Ordinary boot

```powershell
python tools/scenectl.py smoke --timeout 15
Get-Content build/dev/serial.log -Tail 10
```

The build produces separate `scene-kernel.elf`, `init.elf`, `sh.elf` and utility
files. While preparing media, `scenectl.py` sorts the programs by name and
writes an uncompressed [CPIO newc](https://docs.kernel.org/driver-api/early-userspace/buffer-format.html)
archive at `/boot/initramfs.cpio`. The [Limine configuration](https://github.com/Limine-Bootloader/Limine/blob/trunk/CONFIG.md)
loads it via `module_path`. The archive omits host timestamps. The kernel
borrows module bytes and indexes up to 512 regular files and 256 implicit directories.
It rejects truncation, missing trailers, duplicates, file/directory collisions,
dot components, links and out-of-range records. Read the actual public header at
`/share/sdk/include/scene/abi.h` and sources for the shell, six commands, `mkinit`,
startup assembly, system call wrappers, string and memory libraries in `/share/sdk/src`.
The compiler entry `/share/cc.c` includes the implementation files from
`/share/compiler/` using their original relative paths.
`--programs` checks unordered and conflicting entries, both capacity limits and
failure rollback. `--files` checks relative paths, enumeration and read-only
enforcement. Run `cat /share/sdk/include/scene/newc.h` to inspect the limits.

### Rebuild the boot archive in Terminal

```text
cat /share/sdk/boot.list
mkinit /data/boot.cpi
```

[`mkinit`](../../../user/programs/mkinit.c) writes a newc archive to an unused path and leaves
the current boot media untouched. The default manifest includes itself and
omits optional kernel and program sources, private headers and scripts. Use
`mkinit OUTPUT LIST NAME SOURCE` with up to six replacement pairs.
For example, after [building a static shell](native-compiler.md), run
`mkinit /data/next.cpi /share/sdk/boot.list bin/sh /data/sh.elf`.

Boot with `python tools/scenectl.py run --kernel-sdk` and use a disk with
unused output paths. Run these commands in Terminal to build 23 static
programs and put them in a new archive.

```text
sh -e < /share/sdk/user.sh
cat /share/sdk/user.map
mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map
```

`mkinit OUTPUT LIST @MAP` reads a manifest name such as `bin/init` on one line
and an absolute source such as `/data/init.elf` on the next. Source paths accept
up to 1023 bytes including spaces and UTF-8 without quoting. Control characters,
backslashes, empty components and dot components are invalid. Line endings
follow the manifest rules. Each name may appear once. Use a nonempty map
of up to 64 KiB and 512 pairs. Nesting and mixing with command-line pairs
are invalid. Both files share a volume revision. Invalid input cancels publication.

A custom list contains one relative path per line, with LF, CRLF or a final
line without a newline. Unchanged inputs come from the same absolute paths.
Use printable ASCII paths of up to 126 bytes under `bin/` or `share/`.
Include `bin/init`. Blank lines, backslashes, empty or dot components,
duplicates and file/directory collisions are invalid. Limits are 64 KiB
for the list and 16 MiB for the archive. Programs need AMD64 ELF64 executable
or PIE headers. The system validates segment layout and dependencies at load
time. Entries use bytewise name order, mode 0755 for programs and 0444 for
other files. See [volume revisions and exclusive publication](../api/storage.md).

Bootstrap enables two-tick PIT slices and loads `/bin/init` and the
[automation service](automation.md) `/bin/aid` from the read-only root. The runtime reads arguments on the private stack, calls C `main` and
passes its return code to `_Exit`. Init spawns and waits for `/bin/echo`.
Init then spawns and waits for `/bin/desktop`. The `echo` command buffers up to
1024 bytes, including spaces and the final newline. It writes short lines in one call
so other services cannot print between arguments during startup. Longer lines
are split at argument boundaries. The serial log includes these lines in order.

```text
ELF64 entry: /bin/init
SceneOS user program launched by init
Init waited for /bin/echo
Desktop ready
```

In [serial mode](build-and-run.md), init launches `/bin/sh`, waits and restarts
it on exit. Backspace or DEL erases a Unicode scalar. Ctrl+U clears the line.
Ctrl+C cancels editing without killing a running program. Ctrl+D returns EOF
on an empty line and submits a nonempty one. Run `cat | upper`, type a line,
check its uppercase output and press Ctrl+D on an empty line to return.

The desktop talks to individual graphical clients over the
[window protocol](../api/desktop.md). Terminal connects the shell's three
standard streams. Programs access files, processes and messaging via
[system calls](../api/process.md). In `--shell` and `--files` a focused
program replaces the desktop. Bootstrap then logs `Init process reaped`.
The runtime keeps entry, system calls and integer copies in `user/arch/x86_64`.
`user/libc` provides string and memory operations, output, process and messaging
functions. It implements early SceneOS interfaces with limited POSIX coverage.

## Static loader limits

The kernel validates [ELF program headers](https://gabi.xinuos.com/elf/07-pheader.html)
for little-endian static x86-64 ET_EXEC. Limits are 64 program headers and
4096 image pages. PT_LOAD segments use increasing virtual addresses and
disjoint pages. Read permission is required, W+X forbidden and file and
virtual page offsets must match. Entry must point into file-backed executable
bytes. Prefixes, tails and BSS start at zero. Interpreters, dynamic linking,
executable stacks, out-of-range data and stack collisions are rejected.
Spawn rolls back the unpublished address space after any loading failure.

## Static TLS

User C uses local-exec. The linker places `.tdata` and `.tbss` in a read-only
PT_TLS header. The writable PT_LOAD starts on a new page even with only zero
storage. The loader accepts at most one nonempty template of up to 64 KiB
with alignment up to 4096. Initialized bytes must match the address and file
range of a non-executable PT_LOAD. Zero-only templates are supported.

The thread pointer sits one page below the lower stack guard. `FS:0` points
back to it. Following [LLD's x86-64 Variant II layout](https://github.com/llvm/llvm-project/blob/main/lld/ELF/InputSection.cpp), padding
below the pointer preserves the template address modulo its alignment.
Private writable NX pages hold the initialized bytes and zero fill. A guard
below the block excludes image mappings. Images without PT_TLS need no extra
pages. The runtime uses C17 `_Thread_local` for `errno`.

## Dynamic programs

The [native compiler](native-compiler.md) compiles object files, links dynamic programs and creates packages in Terminal.

Run `calc '(1.5+2)*3' | cat` in an ordinary Terminal for `10.5`. The static
desktop calculator and `scene-arithmetic@1` build the same arithmetic source.
The shell calculator and that library share one `scene-c@1` module per process.

In `user/loader/runtime.cmake`, use `scene_shared(target identity sources...)`
for a library and `scene_pie(name sources...)` for an application. Declare each
direct dependency using `scene_needs(target library)`. Add programs to `bin/`
and libraries to `share/` in the archive builder. The targets use PIC, SysV
hashing, eager binding, a non-executable stack and RELRO. Use default visibility
and distinct public symbol names under the [startup ABI](../api/runtime-linking.md).

Keep [historical fixtures](../project/compatibility-policy.md) byte-identical when
editing public headers, libraries or loaders. `--shell` checks declarations with
Clang and parses actual dynamic exports before loading old programs from the archive.

`python tools/scenectl.py smoke --shell --cpus 4 --timeout 45` checks real pipelines,
transitive calls, constructors, reverse finalization, multi-page zero fill, TLS
alignment and errno, RELRO and code write protection and non-executable data.
Only this profile packages negative images covering missing libraries, identity
and path errors, absent symbols, invalid tables, bounds and stack flags. Require
exit 126, the expected diagnostic and no application output, then launch again
successfully via a relative path.

## Validation

`python tools/scenectl.py smoke --programs --timeout 25` adds a separate
`/bin/lifecycle`. Two process trees check arguments, data, multi-page BSS,
parent-child messages, a wait retry after bad output, a read-only code fault
and orphan adoption. Kernel checks cover malformed archives, 27 ELF field
mutations, free pages and heap recovery. TLS checks cover a multi-page template
and zero fill, nonzero alignment residue, errno across sleep, a guard fault,
legacy images and rollback at eight allocation sites. Tests also check nonblocking wait,
denied input and display access, bad blit buffers and out-of-bounds rectangles.

Anonymous memory checks fail each of six allocations for three pages and
their page tables, preserve image and guard pages, commit the full 32 MiB,
reject further allocation, then verify frame and table counts. User tests
cover 32 slots, isolation at identical addresses, zeroed reuse, invalid frees,
both guards, use after release and instruction fetch on an NX page. Two
rounds check resources after normal exits, faults and orphan reaping.

## User shell

`cpu` prints the current CPU, available CPUs and [allowed CPUs](../api/process.md).
`cpu 0` pins itself before printing. Boot with `--cpus 4` and try `cpu 1 cpu`.
The child should print `CPU 1` and `Allowed 1`. In `cpu 1 calc 1+2 | cat`
the calculator runs on logical CPU 1 and the shell keeps its original mask.
Names containing a slash are paths. Others resolve under `/bin`. Invalid
indices return 2, launch failures 127 and child faults 1. Otherwise the
command returns the child's exit code.

`lspci` lists [PCI functions](pci.md) discovered at boot. Try `lspci | upper`
or `lspci > /data/pci.txt`. The command reads a boot snapshot with no
configuration writes or hotplug refresh.

`/bin/sh` accepts a command via `-c` or reads lines from standard input.
`sh -e < FILE` suppresses prompts, executes the last line even without a
final newline and stops at the first failing command or pipeline, returning
its status. A pipeline uses the last stage's exit code. The shell
supports single and double quotes, escaping, up to eight pipeline stages,
input on the first stage and truncating or appending output on the last.
Bare command names resolve in `/bin`. Builtins are `help`, `cd` and `exit`.
Programs include `echo`, `cat`, `ls`, `pwd`, `upper`, `wc`, `calc`, `sleep`,
`mkdir`, `rmdir`, `rm`, `cp` and `mv`. Variable
expansion, globs, background commands and job control remain pending.

`calc (1.5+2)*3` prints `10.5`. It accepts signs, the four arithmetic operations
and parentheses. Results use double precision and round to at most six places.
Use at most 15 digits per decimal number, absolute values up to one billion
including intermediate results, and recursion depth up to 32. Syntax errors,
range violations and division by zero exit with code 2. The desktop test types
`calc 11/10` and reads back `1.1` after the terminal scrolls.

Run `sleep 0.5` to wait half a second. Counter remains usable. Pass one
nonnegative duration in seconds with up to nine decimal places. Invalid or
overflowing durations exit with status 2. The runtime's `sleep_until` takes
absolute monotonic nanoseconds. `--programs` checks past, invalid and future
deadlines. `--shell` checks fractions, errors, overflow and EOF for
`sleep 0.001 | wc`.

In Terminal or a Files name field press Ctrl+Shift+U and type one to six hex
digits such as `1f680`. Press Enter, Space or click the preview to insert 🚀.
Use Backspace to correct or Esc to cancel. Insertion never runs the command.
Missing glyphs use a box and keep the original UTF-8 bytes on disk.

Type `e`, then Ctrl+Shift+U, `301`, Enter. The displayed `é` takes one
cursor step in Terminal and Files. Backspace or Delete removes it in one edit.
Selections, clipboard transfers and shell input preserve the original bytes.
Canonically equivalent names may still designate different files.

F9 or Ctrl+Space toggles [offline Pinyin](input-and-ps2.md). Type `echo `
then F9, `nihao`, Space twice and Enter. F9 restores the previous layout.
Wide characters occupy two terminal cells.
In Terminal or a Files name field type `nihaoshijie`, then 6 twice for 你好世界.
Use 6–8 or click a word, Page Up and Page Down to browse words, and Backspace
to undo one selection.
F8 or the taskbar layout button cycles US, INTL, DE and AR. In INTL type apostrophe
then E for é. In DE press right Alt with E for €. For Arabic, type `echo ` in US, press F8 three
times, type S, B, L for سلام, then Enter and F8 to restore US. B inserts two
letters. Arrow keys move in logical order, including between those letters.
Deletion, clipboard and file names use the original characters.
Terminal edits extended
grapheme clusters and sends up to 4095 UTF-8 bytes plus newline. Each program argument accepts up to 1023 bytes plus terminator.
Use Left, Right, Home, End,
Backspace and Delete for editing. Up and Down browse the last 32 nonempty
commands in this session. Down past the newest entry restores the draft,
selection and caret. The wheel scrolls three lines per notch. Page Up and
Page Down keep one line of overlap. Typing returns to live output. The terminal
retains up to 16,384 graphemes and line breaks combined and rewraps on resize.
Use Esc or Ctrl+C with no selection to clear the edit line. Ctrl+C does not signal programs
yet. Ctrl+D closes session input. Overlong input blocks Enter until Esc clears
the line. Launch graphical clients from Start, Win, Ctrl+Esc or F1. Typing `counter`,
`calculator` or `terminal` directly prints a hint. Calculator supports decimal
arithmetic, parentheses and chaining. Enter or equals evaluates, Backspace
corrects and C clears.

To add an application, include the executable in `user/CMakeLists.txt` and
`tools/scenectl.py`. Supply a name, path, icon and colors in the catalogue in
`user/desktop/windows.c`. Call `window_register` before drawing and committing.
Loop on `window_event`, handling close and lost input. Each instance has
independent process, window, input and exit handling.

```sh
cd /data
echo "hello SceneOS" | upper > msg.txt
cat msg.txt
wc -c < msg.txt
ls /bin
```

Use `ls -p` to mark directories with a slash. Creation and removal commands
support multiple paths and report each failure. On an empty data disk, try
this sequence to create a directory, read and write a file and clean up.

```sh
mkdir /data/work
echo note > /data/work/a.txt
ls -p /data
cp /data/work/a.txt /data/work/b.txt
mv /data/work/b.txt /data/note.txt
cat /data/note.txt
rm /data/work/a.txt /data/note.txt
rmdir /data/work
```

`cp` copies regular files, including boot programs and resources, without
granting execute access. `mv` moves files and subtrees inside `/data`. Neither
overwrites a destination. Multiple sources require an existing target directory.
Missing arguments return 2. Individual failures return 1 after processing
the remaining paths. Copies use a private `.TMP` file in the data root until
[publication](../api/storage.md). Copies exclude writers to the source and
discard staging on a conflicting volume commit. Abnormal exit can leave the
temporary file behind.

Use single or double quotes for spaces. On an empty data volume, try

```sh
mkdir "/data/课程 笔记"
echo 你好 > "/data/课程 笔记/Résumé.txt"
cat "/data/课程 笔记/résumé.txt"
ls "/data/课程 笔记"
```

In Terminal type `echo 10 > /data/`, press F9, type `nihao`, confirm with Space
twice, then press F9 and Enter. Enter `cat /data/你好` the same way to read
`10`. Programs can enumerate long names with `listdir_ex` and `SCENE_FILENAME_CAP`.
Use `SCENE_PATH_CAP` for paths.

`python tools/scenectl.py smoke --files --cpus 8 --virtio-disk` pins eight
children to CPUs. Each appends two 73-byte records via an inherited descriptor
and reads an independently opened reference file, checking offset preservation
on a bad destination. The parent checks all 16 records for size, contents and
per-writer order before unlinking. Require read and write CPU masks and
reclamation on both boots. The host checks the resulting directory tree.

`--shell` also tests [service requests](../api/process.md). Eight clients each
send sixteen 2048-byte requests. Check FIFO order, kernel-supplied identity,
zero reply tails, retry after bad buffers, cycle rejection, grants and revocation,
foreign and late reply rejection, fault exit and cross-CPU cleanup. The mailbox
remains independent during calls.

`python tools/scenectl.py smoke --shell --cpus 8 --timeout 45` starts eight
writers and eight readers. Each writer reads 64 records at a shared archive
offset and sends them down one pipe. Readers report through IPC. The parent
checks all 512 indices, check fields and per-writer sequence numbers.
A full pipe tests failed copies and shared position. Other cases cover a
whole page crossing the ring boundary, EOF and EPIPE on last close. Serial
must confirm every CPU read and wrote, with pipes, open files and processes
reclaimed. Retry with `--shell --cpus 4 --accel whpx --timeout 45` or `--accel kvm`.

`--shell` checks prompts in a multiline pipe session, failed-command cleanup,
reader exit, 8193 bytes over 4096-byte pipes, redirected contents and statuses.

## Start and taskbar

Click Start or press Win, Ctrl+Esc, F1 or Win+S. Type part of an installed
app's English name or try `cmd`, `calc` or `explorer`. Search ignores case.
Position the caret with Left, Right, Home, End or a click. Use Ctrl+A,
Backspace, Delete or the clear button to edit. Choose with Up, Down, Tab,
Shift+Tab or the wheel, Enter to launch, Esc to dismiss. Enter on an empty
result does nothing. Right-click Start or use Win+X for Show desktop, app
search, Files, Settings and Terminal.

Hover over a task to preview its window. Click the thumbnail to activate or
its close button to close just that window. Middle-click or Shift-click a
task to request a new instance. Settings stays single-instance. Use Win+T
or Win+Shift+T to cycle, then Left, Right, Tab, Home or End. Enter or Space
activates, Esc cancels. Right-click a task or press Shift+F10 while navigating
to manage an individual window, including minimizing or closing a background
window without first activating it.

## Desktop shortcuts

Win+D or the far end of the taskbar hides visible windows. Click to select,
double-click or press Enter to open. Click empty space to focus the desktop.
Navigate with arrows, Home, End, Tab and Shift+Tab. Drop on an empty cell to
move or another shortcut to swap. Press Esc or release over the taskbar or a
window to cancel. Use the taskbar to return to an application.

Right-click a shortcut or the background, or use Menu or Shift+F10 with
desktop focus. Arrange icons restores the default order. After Hide icons
use Show icons on the background. Choose Save layout to persist positions
and visibility to the data disk. Dragging alone leaves the disk unchanged.
Out-of-range icons temporarily occupy free cells on a smaller workspace.
Switch back to recover the wider layout or drag to adopt the visible one.

## Application buttons

Counter, Calculator and Settings share a button implementation. Hover outlines
a button and holding it darkens the face. Release on the same button to act.
Release over another control or window, or press Esc to cancel. Tab and
Shift+Tab move focus. Counter uses Space or Enter on the focused button and
defaults to increment. Calculator uses Space for the focused button and keeps
Enter for evaluation. In Settings use arrows to choose and Enter to apply.

## Settings

Press Win+I or F1, Up, Enter to open **Settings**. Opening it again returns to the same
window. Move between rows with Up and Down and change the choice with Left and
Right. Home and End jump to the first and last choices. Space cycles options.
You can also click an option. Day and Night themes apply to the desktop and all
five built-in clients. Scale is 100%, 125% or 150%. Options that would clip
windows are disabled. Keyboard layout and Pinyin follow F8 and F9. Pointer
speeds are half, normal and 1.5 times normal.

- Press Enter on an option row or click Apply to try a choice. Esc discards
  pending edits.
- Defaults selects Day, 100%, US, Pinyin off and normal speed. Apply or save
  to use them.
- F8 and F9 update unedited rows. Returning to the applied value clears an edit.
- Closing with pending edits offers Save, Discard and Cancel. Move with Tab or
  arrows and confirm with Enter or Space. Cancel has initial focus. Esc also
  returns to the draft. Discard keeps previously applied session values.
- Ctrl+S, S or Save applies the choices and stores them on the data disk. Boot with
  the same disk to restore them. Session changes work without writable storage.
  On conflict inspect `/data/SCENE.CFG` and `/data/SCENE.TMP`, preserving your
  own files. Failed saves keep the window open and preserve applied session
  values. The next boot reads external changes.

## Copy and paste between windows

Type `2+3` in Terminal and press Ctrl+Shift+C. Open Calculator, press Ctrl+V
and then Enter to get 5. Copy with Ctrl+C and return with Alt+F4. In Terminal
press Ctrl+A followed by Ctrl+V to replace the expression. The bottom right
status briefly shows Copied, No copy, Empty or Cleared.

- Copy with Ctrl+Shift+C or Ctrl+Insert. Paste with Ctrl+V, Ctrl+Shift+V or
  Shift+Insert. Ctrl+Shift+Delete clears the clipboard. It lasts until the
  next copy, clear or desktop exit and stays separate from the host clipboard.
- Press Ctrl with = or + to enlarge Terminal text, or Ctrl with - to reduce it.
  Ctrl+wheel over the client also works. Ctrl+0 restores 16 logical pixels.
  The range is 14 to 28 in steps of two. Non-default sizes appear at the
  lower right. Each new Terminal starts at 16. Zoom reflows the original
  text and keeps the scrollback anchor and selection.
- In Terminal click to position the edit caret. Drag to select edits, output
  or scrollback. Double-click groups adjacent characters of the same class.
  Triple-click selects a line. Shift with Left, Right, Home or End selects input.
  Right-click or press Menu or Shift+F10 for Copy, Paste or Select all input. Ctrl+C
  copies and deselects a selection. With none it clears the edit and keeps
  the clipboard. Ctrl+Shift+C defaults to copying the entire edit. Typing or
  pasting replaces selected input. Only Enter submits to the shell. Copies
  join soft wraps, replace line breaks with spaces and reject totals over 4095 bytes.
- In Files, Ctrl+C copies the selected path or the current directory when
  empty. In fields, Ctrl+C copies selected text. Without a selection,
  Ctrl+Shift+C copies the entire edit and Ctrl+C clears a name field while
  keeping the previous clipboard. Quote paths with spaces or shell metacharacters before execution.
- Counter and Calculator also accept Ctrl+C to copy. Counter accepts one to
  four digits. Calculator accepts up to 95 bytes of digits, spaces, decimal
  points, parentheses and arithmetic operators. Press Enter to evaluate.

## File manager

Open **Files** from Start or with Win+E. It starts in `/data`, or at the root without a data
volume. Click a place in the sidebar or select a directory and press Enter.
Each instance owns its working directory. Open previews the first 4096 bytes
as text or hex without executing the file. Info pages through the full name.

| Task | Controls |
| --- | --- |
| Select | Click or use Up and Down. Home and End reach the first and last item in the directory. Page Up and Page Down move a screenful. Left, Right and sidebar arrows change pages |
| Scroll | The wheel moves three rows per notch. Drag the thumb or click the track without changing selection. Esc cancels a drag. Shift+F10 reveals the selected item again |
| Open and return | Double-click, Open or Enter. Esc or Alt+Left leaves preview. Alt+Up, the Up button or Backspace goes to the parent. F5 refreshes |
| Back and forward | Alt+Left and Alt+Right, the arrows before the path or supported mouse side buttons |
| Buttons | Tab or Shift+Tab to focus, Space to activate. Enter cannot confirm deletion or a transfer. Release outside to cancel |
| Address | Click the path or press Ctrl+L or Alt+D to select it. Enter an absolute or relative path and press Enter to visit a folder or preview a file. Esc cancels |
| Create | Ctrl+Shift+N, +Dir or n for a folder, +File or f for an empty file. Enter a name without slashes |
| Rename and inspect | F2 selects the file stem or full directory name. Press Alt+Enter or i for the full name and size |
| Copy and move | c copies a regular file. m moves a file or directory. Enter a complete destination such as `/data/备份.txt` or `../notes`. Existing targets are protected |
| Delete | Del opens confirmation. Y or Delete on screen permanently removes a file or empty directory. Esc cancels |

Right-click a row to select it and open, copy, rename, delete or inspect it.
Right-click empty list space to create a folder, paste a file or refresh.
Read-only folders disable changes. Right-click an edit field to copy, paste or
select all. The Menu key or Shift+F10 opens the menu at the current selection.
Use Up, Down and Enter. Esc or an outside click dismisses it. Delete still
asks for confirmation and folder paste shows both paths for review.

Each window keeps up to 16 directory locations. A visit reads the directory
again and restores the page and selection only for the same filesystem
revision. A missing destination leaves the current directory in place.
Opening another directory after Back clears forward history. Info gives
the exact byte count when the size column uses abbreviated units.

In either field, click to place the caret, drag to select or use Ctrl+A.
Shift extends selection with Left, Right, Home and End. Typing or pasting
replaces selected graphemes. Backspace or Delete removes them. F2 keeps
the last file extension and selects an entire name such as `.profile`.
Press End to append to the full name. Type spaces directly. F9 toggles
Pinyin, Enter applies and Esc cancels. Pasting a path waits for Enter. Letter shortcuts use lowercase. Use buttons when Pinyin is active.
After renaming, the [directory index](../api/storage.md) selects the new
position. If Files changed appears after another process writes to disk,
refresh and reselect. Esc cancels a copy after pending block I/O returns,
then removes the staging file. Copies use a stable read handle and share
staging and publication code with cp. Recursive directory copy, a recycle bin
and editable text documents remain outside this version.

### Drag and drop and the file clipboard

Hold a file or folder row and move the pointer. A plus marks a window that
accepts drops. A minus marks other targets. The receiving client checks the
specific location and permissions. Press Esc during a drag to cancel.

- Drop on a folder in the same window or a folder or empty list area in
  another Files window. Empty space targets the current directory. Move a
  window by its title first if the destination is covered.
- Alternatively select an entry, press Ctrl+C or Ctrl+Shift+C, navigate to the destination
  and press Ctrl+V. Page through both paths with Left and Right. Click Copy or
  press c for regular files. Click Move or press m for writable files and
  directory trees. Esc cancels. Existing destinations are protected. Refresh
  other windows with F5. After volume changes select and copy again. Text
  fields receive plain paths.
- Drop onto Terminal to insert a double-quoted absolute path at the cursor
  with word separators. Type `cat`, drag a file with spaces into the terminal,
  check the result and press Enter. Unfinished quotes or escapes, stale
  revisions and overflow reject the edit. Use Esc to clear. Dragging leaves
  the clipboard unchanged.
