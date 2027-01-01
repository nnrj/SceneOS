"""Ship bootstrap inputs and check guest-generated packages without executing them."""

from pathlib import Path
import re
import struct
import subprocess
import tempfile
from hashlib import sha256

if __package__:
    from . import data_disk, newc, package
else:
    import data_disk
    import newc
    import package

ROOT = Path(__file__).resolve().parents[1] / "user"
COMMANDS = ("cat", "echo", "ls", "pwd", "sh", "upper", "wc")
KERNEL_ASM = {"memory": "MEMORY.O", "halt": "HALT.O", "descriptors": "DESC.O", "user": "USER.O",
              "context": "CONTEXT.O", "exceptions": "EXCEPT.O", "interrupts": "IRQ.O"}
KERNEL_C = {
    "limine_boot.c": ("kernel/boot/limine_boot.c", "LIMINE.O", "kernel/src/boot/limine_boot.c"),
    "main.c": ("kernel/main.c", "KMAIN.O", "kernel/src/main.c"),
    "ranges.c": ("kernel/ranges.c", "RANGES.O", "kernel/src/boot/ranges.c"),
    "memory.c": ("memory.c", "MEM.O", "common/memory.c"),
    "utf8.c": ("kernel/utf8.c", "UTF8.O", "common/text/utf8.c"),
    "framebuffer.c": ("kernel/framebuffer.c", "FRAME.O", "kernel/src/graphics/framebuffer.c"),
    "acpi.c": ("kernel/acpi.c", "ACPI.O", "kernel/src/arch/x86_64/acpi.c"),
    "hpet.c": ("kernel/hpet.c", "HPET.O", "kernel/src/arch/x86_64/hpet.c"),
    "madt.c": ("kernel/madt.c", "MADT.O", "kernel/src/arch/x86_64/madt.c"),
    "irq.c": ("kernel/irq.c", "IRQCORE.O", "kernel/src/core/irq.c"),
    "key_state.c": ("kernel/key_state.c", "KEYS.O", "kernel/src/drivers/input/key_state.c"),
    "ps2_keyboard.c": ("kernel/ps2_keyboard.c", "PS2KBD.O", "kernel/src/drivers/input/ps2_keyboard.c"),
    "ps2_keyboard_protocol.c": ("kernel/ps2_keyboard_protocol.c", "PS2KEY.O", "kernel/src/drivers/input/ps2_keyboard_protocol.c"),
    "ps2_controller.c": ("kernel/ps2_controller.c", "I8042.O", "kernel/src/drivers/input/ps2_controller.c"),
    "ps2_mouse.c": ("kernel/ps2_mouse.c", "PS2MSE.O", "kernel/src/drivers/input/ps2_mouse.c"),
    "ps2_mouse_protocol.c": ("kernel/ps2_mouse_protocol.c", "PS2PTR.O", "kernel/src/drivers/input/ps2_mouse_protocol.c"),
    "timer.c": ("kernel/timer.c", "PIT.O", "kernel/src/arch/x86_64/timer.c"),
    "serial.c": ("kernel/serial.c", "SERIAL.O", "kernel/src/arch/x86_64/serial.c"),
    "log.c": ("kernel/log.c", "LOG.O", "kernel/src/core/log.c"),
    "console.c": ("kernel/console.c", "CONSOLE.O", "kernel/src/core/console.c"),
    "tsc.c": ("kernel/tsc.c", "TSC.O", "kernel/src/arch/x86_64/tsc.c"),
    "clock.c": ("kernel/clock.c", "CLOCK.O", "kernel/src/core/clock.c"),
    "local_timer.c": ("kernel/local_timer.c", "LAPIC.O", "kernel/src/core/local_timer.c"),
    "timer_queue.c": ("kernel/timer_queue.c", "TIMERS.O", "kernel/src/core/timer_queue.c"),
    "guard.c": ("kernel/guard.c", "GUARD.O", "kernel/src/memory/guard.c"),
    "slab.c": ("kernel/slab.c", "SLAB.O", "kernel/src/memory/slab.c"),
    "heap.c": ("kernel/heap.c", "HEAP.O", "kernel/src/memory/heap.c"),
    "input.c": ("kernel/input.c", "INPUT.O", "kernel/src/core/input.c"),
    "initramfs.c": ("kernel/initramfs.c", "NEWC.O", "kernel/src/core/initramfs.c"),
    "text_input.c": ("kernel/text_input.c", "TEXTKEY.O", "kernel/src/core/text_input.c"),
    "elf.c": ("kernel/elf.c", "LOADER.O", "kernel/src/core/elf.c"),
    "regions.c": ("kernel/regions.c", "REGIONS.O", "kernel/src/memory/regions.c"),
    "physical.c": ("kernel/physical.c", "PHYSICAL.O", "kernel/src/memory/physical.c"),
    "paging.c": ("kernel/arch/x86_64/paging.c", "PAGING.O", "kernel/src/arch/x86_64/paging.c"),
    "smp.c": ("kernel/arch/x86_64/smp.c", "SMP.O", "kernel/src/arch/x86_64/smp.c"),
    "parallel.c": ("kernel/core/parallel.c", "PARALLEL.O", "kernel/src/core/parallel.c"),
    "thread.c": ("kernel/core/thread.c", "THREAD.O", "kernel/src/core/thread.c"),
    "context.c": ("kernel/arch/x86_64/context.c", "CTXCORE.O", "kernel/src/arch/x86_64/context.c"),
    "exceptions.c": ("kernel/arch/x86_64/exceptions.c", "IDT.O", "kernel/src/arch/x86_64/exceptions.c"),
    "interrupts.c": ("kernel/arch/x86_64/interrupts.c", "INTS.O", "kernel/src/arch/x86_64/interrupts.c"),
    "descriptors.c": ("kernel/arch/x86_64/descriptors.c", "GDT.O", "kernel/src/arch/x86_64/descriptors.c"),
    "apic.c": ("kernel/arch/x86_64/apic.c", "APIC.O", "kernel/src/arch/x86_64/apic.c"),
    "arch/pci.c": ("kernel/arch/x86_64/pci.c", "PCICFG.O", "kernel/src/arch/x86_64/pci.c"),
    "drivers/pci.c": ("kernel/drivers/pci.c", "PCI.O", "kernel/src/drivers/pci.c"),
    "pci_driver.c": ("kernel/drivers/pci_driver.c", "PCIDRV.O", "kernel/src/drivers/pci_driver.c"),
    "ata.c": ("kernel/arch/x86_64/ata.c", "ATA.O", "kernel/src/arch/x86_64/ata.c"),
    "block.c": ("kernel/core/block.c", "BLOCK.O", "kernel/src/core/block.c"),
    "virtio_pci.c": ("kernel/drivers/virtio_pci.c", "VPCI.O", "kernel/src/drivers/virtio_pci.c"),
    "virtio_block.c": ("kernel/drivers/virtio_block.c", "VBLK.O", "kernel/src/drivers/virtio_block.c"),
    "ahci.c": ("kernel/drivers/ahci.c", "AHCI.O", "kernel/src/drivers/ahci.c"),
    "virtio_rng.c": ("kernel/drivers/virtio_rng.c", "VRNG.O", "kernel/src/drivers/virtio_rng.c"),
    "virtio_net.c": ("kernel/drivers/virtio_net.c", "VNET.O", "kernel/src/drivers/virtio_net.c"),
    "e1000.c": ("kernel/drivers/e1000.c", "E1000.O", "kernel/src/drivers/e1000.c"),
    "nic.c": ("kernel/core/nic.c", "NIC.O", "kernel/src/core/nic.c"),
    "hda.c": ("kernel/drivers/hda.c", "HDA.O", "kernel/src/drivers/hda.c"),
    "audio.c": ("kernel/core/audio.c", "AUDIO.O", "kernel/src/core/audio.c"),
    "usb_hid.c": ("kernel/drivers/input/usb_hid.c", "USBHID.O", "kernel/src/drivers/input/usb_hid.c"),
    "usb.c": ("kernel/drivers/usb.c", "USB.O", "kernel/src/drivers/usb.c"),
    "xhci.c": ("kernel/drivers/xhci.c", "XHCI.O", "kernel/src/drivers/xhci.c"),
    "keymap.c": ("text/keymap.c", "KEYMAP.O", "common/text/keymap.c"),
    "virgl.c": ("kernel/drivers/virgl.c", "VIRGL.O", "kernel/src/drivers/virgl.c"),
    "virtio_gpu.c": ("kernel/drivers/virtio_gpu.c", "VGPU.O", "kernel/src/drivers/virtio_gpu.c"),
    "display.c": ("kernel/graphics/display.c", "DISPLAY.O", "kernel/src/graphics/display.c"),
    "fat_name.c": ("kernel/fs/fat_name.c", "FATNAME.O", "kernel/src/fs/fat_name.c"),
    "fat_transaction.c": ("kernel/fs/fat_transaction.c", "FATTX.O", "kernel/src/fs/fat_transaction.c"),
    "fat32.c": ("kernel/fs/fat32.c", "FAT32.O", "kernel/src/fs/fat32.c"),
    "vfs.c": ("kernel/fs/vfs.c", "VFS.O", "kernel/src/fs/vfs.c"),
    "ipc.c": ("kernel/core/ipc.c", "IPC.O", "kernel/src/core/ipc.c"),
    "request.c": ("kernel/core/request.c", "REQUEST.O", "kernel/src/core/request.c"),
    "process.c": ("kernel/core/process.c", "PROCESS.O", "kernel/src/core/process.c"),
    "syscall.c": ("kernel/core/syscall.c", "SYSCALL.O", "kernel/src/core/syscall.c"),
    "program.c": ("kernel/core/program.c", "PROGRAM.O", "kernel/src/core/program.c"),
}


def sources() -> dict[str, bytes]:
    seed = (ROOT / "programs/cc.c").read_text(encoding="utf-8")
    pieces = re.findall(r'^#include "compiler/([a-z0-9]+\.c)"$', seed, re.M)
    available = {p.name for p in (ROOT / "compiler").glob("*.c")}
    if not pieces or len(pieces) != len(available) or set(pieces) != available:
        raise ValueError("inconsistent native compiler sources")
    result = {"share/cc.c": (ROOT / "programs/cc.c").read_bytes(),
              "share/primes.c": (ROOT / "examples/primes.c").read_bytes()}
    for piece in pieces:
        result[f"share/compiler/{piece}"] = (ROOT / "compiler" / piece).read_bytes()
    for name in ("scene.h", "errno.h", "string.h"):
        result["share/sdk/include/" + name] = (ROOT / "include" / name).read_bytes()
    for name in ("scene/abi.h", "scene/memory.h", "scene/newc.h"):
        result["share/sdk/include/" + name] = (ROOT.parent / "include" / name).read_bytes()
    result["share/sdk/src/string.c"] = (ROOT / "libc/string.c").read_bytes()
    result["share/sdk/src/runtime.c"] = (ROOT / "libc/runtime.c").read_bytes()
    result["share/sdk/src/memory.c"] = (ROOT.parent / "common/memory.c").read_bytes()
    result["share/sdk/src/memory.asm"] = (ROOT.parent / "common/arch/x86_64/memory.asm").read_bytes()
    result["share/sdk/src/runtime.asm"] = (ROOT / "arch/x86_64/runtime.asm").read_bytes()
    for name in KERNEL_ASM:
        if name == "memory":
            continue
        result[f"share/sdk/src/kernel/{name}.asm"] = (ROOT.parent / f"kernel/src/arch/x86_64/{name}.asm").read_bytes()
    for name in (*COMMANDS, "mkinit"):
        result[f"share/sdk/src/{name}.c"] = (ROOT / f"programs/{name}.c").read_bytes()
    return result


def rejected(binary_dir: Path) -> dict[str, bytes]:
    cases = [
        b"int main(void) { return 0 }", b"int main(void) { return x; }",
        b"int main(void) { return 9223372036854775808; }",
        b"int main(void) { break; }", b"int main(void) { return puts(); }",
        b"long f(void); int main(void){return f();}", b"/* unfinished",
        b"int main(void){return " + b"(" * 500 + b"1" + b")" * 500 + b";}",
        b"int main(void){}\0trailing", b" " * 131073,
        b"#include <../cc.c>\nint main(void){}",
        b"#define LOOP LOOP\nint main(void){return LOOP;}",
        b'_Static_assert(sizeof(struct scene_stat) == 24, "wrong"); int main(void){}',
        b"struct wrong { int x; int x; }; int main(void){}",
        b"#ifndef UNUSED\nint main(void){}",
        b"int main(void){struct scene_stat x; return x.missing;}",
        b"int read(int fd); int main(void){}",
        b"int main(void){return (0 ? 1 : );}",
        b"int main(void){int a[1] = {1, 2};}",
        b"int main(void){long a[2/0];}",
        b"int main(void){long a[10-11];}",
        b"int main(void){long a[3]; return a - (char *)a;}",
        b"int main(void){return sizeof(unknown);}",
        b"int a[2147483647 * 2147483647]; int main(void){}",
        b"_Thread_local int main(void){}",
        b"extern _Thread_local int x; int x; int main(void){}",
        b"_Thread_local char x[65537]; int main(void){}",
        b"_Thread_local char x[65536]; int main(void){}",
        b"#if defined(BAD\nint main(void){}\n#endif",
    ]
    bad = {f"share/bad{i:02d}.c": text for i, text in enumerate(cases)}
    invalid = (b"mov ax, eax", b"jmp nowhere", b"int 0x100", b"main: ret\nmain: ret",
               b"global missing\nret", b"mov rax, [rsi + 2147483648]", b"%ifdef OTHER\nret",
               b"%rep 4097\nnop\n%endrep", b"%rep 2\nnop", b"%assign a 4294967295 * 4294967295",
               b"%macro r 1\nr %1\n%endmacro\nr 0", b"%macro r 1\npush %2\n%endmacro\nr 1",
               b"%macro m 1\npush %1\n%endmacro\nm 1,2", b"ret\nsection .rodata\ndq missing",
               b"ret\nsection .rodata\na: dq a", b"ret\nsection .rodata\nnop", b"test byte [rsp], 256",
               b"%rep 4096\n%rep 4096\n%endrep\n%endrep\nret")
    for i, code in enumerate(invalid):
        bad[f"share/invalid{i:02d}.asm"] = b"bits 64\nsection .text\n" + code
    bad["share/first.c"] = (
        b"#include <errno.h>\n"
        b"extern long scene_raw_call(long number, long a, long b, long c, long d); "
        b"extern long n; long update(long value); static long local; "
        b"extern long seed; static uint8_t code=07; static int bias=-17; "
        b"extern _Thread_local long cell; static _Thread_local int tag; "
        b"static long step(void){return ++local;}"
        b"int main(void){if(scene_raw_call(SCENE_SYS_GETPID,0,0,0,0)!=getpid()) return 2; "
        b"if(cell || tag || errno) return 3; cell=9; tag=5; n=37; "
        b"if(seed!=34 || code++!=7 || ++bias!=-16) return 5; seed+=3; "
        b"if(step()!=1 || update(4)!=42 || n!=42 || step()!=2) return 1;"
        b"if(seed!=41 || code!=8 || bias!=-16) return 6; "
        b"if(open(\"/missing\",0)!=-SCENE_ENOENT || errno!=SCENE_ENOENT || cell!=14 || tag!=5) return 4;"
        b'return puts("two files");}')
    bad["share/second.c"] = (
        b"long n; static long local; static long step(void){return ++local;}"
        b"long seed=042; static uint16_t code=0xcdef; "
        b"_Thread_local long cell; static _Thread_local int tag; "
        b"long update(long value){if(code++!=0xcdef || seed!=37) return 0; "
        b"seed+=value; cell+=++tag+value; n+=step()+value; return n;}")
    bad["share/arch.o"] = (binary_dir / "memory.o").read_bytes()
    return {**bad, "share/layout.c": (ROOT / "compiler/tests/layout.c").read_bytes()}


def object_parts(raw: bytes, *, pointers: int = 0, initialized: bytes = b"",
                 callbacks: dict[int, bytes] | None = None,
                 addresses: dict[int, bytes] | None = None,
                 named: tuple[tuple[bytes, int, bytes], ...] = ()) -> tuple[bytes, bytes, int, list, list]:
    """Independently decode the compiler's ET_REL layout from the data disk."""
    h = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
    if addresses and not initialized:
        raise ValueError("missing initialized data for addresses")
    first_named = 10 + bool(initialized) + bool(pointers or callbacks) + bool(addresses)
    count = first_named + len(named)
    if (h[0][:7] != b"\x7fELF\x02\x01\x01" or
            h[1:] != (1, 62, 1, 0, 0, 64, 0, 64, 0, 0, 64, count, 7)):
        raise ValueError("bad compiler object header")
    sh = [struct.unpack_from("<II4QIIQQ", raw, 64 + i * 64) for i in range(10)]

    def data(section: int) -> bytes:
        start, size = sh[section][4:6]
        chunk = raw[start:start + size]
        if len(chunk) != size:
            raise ValueError("short compiler object section")
        return chunk

    names = data(7)
    named_names = b"".join(name + b"\0" for name, _, _ in named)
    if ([names[s[0]:].split(b"\0", 1)[0] for s in sh] != [
            b"", b".text", b".rodata", b".bss", b".rela.text", b".symtab",
            b".strtab", b".shstrtab", b".note.GNU-stack", b".tbss"] or
            [s[1] for s in sh] != [0, 1, 1, 8, 4, 2, 3, 3, 1, 8] or
            [s[2] for s in sh] != [0, 6, 2, 3, 0, 0, 0, 0, 0, 0x403] or
            sh[9][8] != 8 or sh[9][5] > 65536 or sh[9][5] % 8 or
            sh[4][6:] != (5, 1, 8, 24) or sh[5][6] != 6 or sh[5][8:] != (8, 24)):
        raise ValueError("bad compiler object sections")
    if initialized:
        extra = struct.unpack_from("<II4QIIQQ", raw, 64 + 10 * 64)
        sh.append(extra)
        suffix = b".data\0" + (b".rela.rodata\0" if callbacks else b"") + (b".rela.data\0" if addresses else b"")
        if (pointers or names[extra[0]:] != suffix + named_names or extra[1:4] != (1, 3, 0) or extra[4] % 8 or
                extra[4] < sh[2][4] + sh[2][5] or extra[4] + extra[5] > sh[4][4] or
                extra[6:] != (0, 0, 8, 0) or data(10) != initialized):
            raise ValueError("invalid writable data section")
    if named:
        if not names.endswith(named_names):
            raise ValueError("unexpected named sections")
        end = sh[10][4] + sh[10][5] if initialized else (sh[2][4] + sh[2][5] + 7) & -8
        pos = len(names) - len(named_names)
        for i, (name, alignment, contents) in enumerate(named, first_named):
            extra = struct.unpack_from("<II4QIIQQ", raw, 64 + i * 64)
            start = (end + alignment - 1) & -alignment
            end = start + len(contents)
            if (extra != (pos, 1, 3, 0, start, len(contents), 0, 0, alignment, 0) or
                    end > sh[4][4] or raw[start:end] != contents):
                raise ValueError(f"invalid data or alignment in {name!r}")
            pos += len(name) + 1
        if (end + 7) & -8 != sh[4][4]:
            raise ValueError("unexpected named section extent")
    strings = data(6)
    symbols = []
    for i, (off, info, other, sec, val, size) in enumerate(struct.iter_unpack("<IBBHQQ", data(5))):
        placed = first_named <= sec < count
        if (off >= len(strings) or other or (not placed and sec not in (0, 1, 2, 3, 9) and not (sec == 10 and initialized))
                or info >> 4 != int(i >= sh[5][7])
                or (placed and (info != 1 or not size or val + size > len(named[sec - first_named][2])))
                or (not placed and val + size > sh[sec][5]) or (sec and (sec == 9) != (info & 15 == 6))):
            raise ValueError("invalid symbol in guest object")
        symbols.append((strings[off:].split(b"\0", 1)[0], info, sec, val))
    rels = list(struct.iter_unpack("<QIIq", data(4)))
    for off, kind, index, add in rels:
        if (kind not in (2, 4, 23) or not 0 < index < len(symbols) or off + 4 > sh[1][5]
                or (kind == 23) != (symbols[index][1] & 15 == 6)
                or (index != 1 and add != (0 if kind == 23 else -4))):
            raise ValueError("invalid fixup in guest object")
    cursor = sh[4][4] + sh[4][5]
    if pointers or callbacks:
        extra = struct.unpack_from("<II4QIIQQ", raw, 64 + len(sh) * 64)
        entries = len(callbacks) if callbacks else pointers
        suffix = b".rela.rodata\0" + (b".rela.data\0" if addresses else b"")
        if (names[extra[0]:] != suffix + named_names or extra[1:4] != (4, 0, 0) or
                extra[4] != cursor or extra[5:] != (24 * entries, 5, 2, 8, 24)):
            raise ValueError("invalid read-only relocation section")
        cursor += extra[5]
        sh.append(extra)
        pool = data(2)
        if pointers and (sh[2][8] != 4 or pool != bytes(8 * pointers)):
            raise ValueError("invalid kernel assembly table")
        last = -8
        for i, (off, kind, index, add) in enumerate(struct.iter_unpack("<QIIq", data(len(sh) - 1))):
            if (off < last + 8 or off % 8 or kind != 1 or not 0 < index < len(symbols) or
                    add or pool[off:off + 8] != bytes(8)):
                raise ValueError("invalid read-only fixup")
            name, binding, section, start = symbols[index]
            if callbacks:
                if (callbacks.get(off) != name or (binding, section) not in ((2, 1), (18, 1), (18, 0))
                        or sh[2][8] not in (8, 16) or (section and start >= sh[1][5])):
                    raise ValueError("invalid callback target")
            elif off != i * 8 or section != 1 or start >= sh[1][5]:
                raise ValueError("invalid assembly target")
            last = off
    if addresses:
        extra = struct.unpack_from("<II4QIIQQ", raw, 64 + len(sh) * 64)
        if (names[extra[0]:] != b".rela.data\0" + named_names or
                extra[1:] != (4, 0, 0, cursor, 24 * len(addresses), 5, 10, 8, 24)):
            raise ValueError("invalid writable relocation section")
        cursor += extra[5]
        sh.append(extra)
        for expected, (off, kind, index, add) in zip(sorted(addresses), struct.iter_unpack("<QIIq", data(len(sh) - 1))):
            if (off != expected or off % 8 or kind != 1 or not 0 < index < len(symbols) or add or
                    initialized[off:off + 8] != bytes(8)):
                raise ValueError("invalid writable fixup")
            name, binding, section, start = symbols[index]
            if (addresses[off] != name or binding not in (1, 17) or section not in (2, 3, 10) or
                    start >= sh[section][5]):
                raise ValueError("invalid object address")
    if cursor != sh[5][4]:
        raise ValueError("invalid relocation extent")
    return data(1), data(2), sh[3][5], symbols, rels


def check_cleared_address(raw: bytes) -> None:
    """A repeated designator replaced a nonzero address with a null pointer."""
    code, pool, bss, symbols, rels = object_parts(raw, initialized=bytes(24))
    if (code or pool or bss != 8 or rels or len(symbols) != 4 or
            set(symbols[2:]) != {(b"x", 17, 3, 0), (b"p", 17, 10, 0)}):
        raise ValueError("stale object address after null initializer")


def check_callbacks(raw: bytes) -> None:
    code, pool, bss, symbols, rels = object_parts(
        raw, initialized=struct.pack("<Q32x", 23), callbacks={24: b"scene_clock_monotonic_ns", 72: b"sample_now"},
        addresses={16: b"sample_spare", 32: b"sample_base"},
        named=((b".data.sample", 16, struct.pack("<B15xQQ", 11, 37, 41)), (b".data.other", 1, b"cc\0\0")))
    if (not code or bss != 8 or pool != struct.pack("<16xQ24xQ8xQ8x", 17, 29, 42) or len(symbols) != 11 or
            set(symbols[2:]) != {(b"sample_base", 17, 10, 0), (b"sample_now", 2, 1, 0),
                                (b"sample_spare", 1, 3, 0), (b"sample_refs", 17, 10, 8),
                                (b"sample_head", 1, 13, 0), (b"sample_tail", 1, 13, 16), (b"sample_tag", 1, 14, 0),
                                (b"sample_table", 17, 2, 0), (b"scene_clock_monotonic_ns", 18, 0, 0)} or
            [(kind, symbols[i][0], add) for _, kind, i, add in rels] !=
            [(2, name, -4) for name in (b"sample_base", b"sample_head", b"sample_tail", b"sample_tag")]):
        raise ValueError("unexpected sparse callback table or writable data")


def asm_signature(raw: bytes) -> tuple[bytes, dict, list, list]:
    """Compare NASM and guest code, named addresses and external calls by name."""
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
    sections = [struct.unpack_from("<II4QIIQQ", raw, header[6] + 64 * i) for i in range(header[12])]

    def content(i: int) -> bytes:
        start, length = sections[i][4:6]
        return raw[start:start + length]

    strings = content(header[13])
    ids = {strings[s[0]:].split(b"\0", 1)[0]: i for i, s in enumerate(sections)}
    text = ids[b".text"]
    rodata = ids.get(b".rodata", -1)
    symtab = ids[b".symtab"]
    names = content(sections[symtab][6])
    symbols = []
    offsets = {}
    for off, info, _, sec, value, _ in struct.iter_unpack("<IBBHQQ", content(symtab)):
        name = names[off:].split(b"\0", 1)[0]
        symbols.append((name, sec, value))
        if sec in (text, rodata) and name and info & 15 != 3:
            offsets[name] = (sec == text, value, info >> 4)
    calls = []
    if b".rela.text" in ids:
        for off, kind, index, add in struct.iter_unpack("<QIIq", content(ids[b".rela.text"])):
            if kind not in (2, 4) or add != -4 or not symbols[index][0]:
                raise ValueError("unexpected assembly relocation")
            calls.append((off, symbols[index][0]))
    # NASM addresses the section plus an addend. The guest names each
    # stub. Normalize both to the byte offset within .text.
    table = []
    if b".rela.rodata" in ids:
        for off, kind, index, add in struct.iter_unpack("<QIIq", content(ids[b".rela.rodata"])):
            _, sec, value = symbols[index]
            if sec != text or kind != 1 or value + add not in range(len(content(text))):
                raise ValueError("unexpected vector target")
            table.append((off, value + add))
    return content(text), offsets, calls, table


def verify_assembly(files: dict[str, bytes], expected: dict[str, bytes], binary_dir: Path) -> None:
    for name, key in {**KERNEL_ASM, "runtime": "RUNTIME.O", "shared": "SHARED.O"}.items():
        raw = files[key]
        pointers = {"exceptions": 32, "interrupts": 48}.get(name, 0)
        text, _, _, _, _ = object_parts(raw, pointers=pointers)
        if asm_signature(raw) != asm_signature((binary_dir / (name + ".o")).read_bytes()):
            raise ValueError(f"assembly differs from NASM: {name}")
        expected[key] = raw
        print(f"Guest assembly {name} {len(text)} code bytes SHA-256 {sha256(raw).hexdigest()}")
    print("NASM parity for code, labels, visibility, calls and 80 vector addresses")


USER_DATA = {"FIRST.O": struct.pack("<B3xi", 7, -17), "SECOND.O": struct.pack("<QH", 34, 0xcdef),
             "NSERVICE.O": struct.pack("<H", 49152)}  # first ephemeral UDP port


def verify_objects(files: dict[str, bytes], expected: dict[str, bytes]) -> None:
    for name in ("CC", "SH", "MKINIT", "STR", "MEM", "FIRST", "SECOND", "LIBC"):
        key = name + ".O"
        blob = files[key]
        text, literals, bss, symbols, rels = object_parts(blob, initialized=USER_DATA.get(key, b""))
        if name == "CC" and (not bss or not literals or {r[1] for r in rels} != {2, 4}):
            raise ValueError("compiler missing relocation coverage")
        if name == "MEM" and literals:
            raise ValueError("unused SDK assertion strings in memory object")
        if name == "LIBC":
            if (b"last_error", 6, 9, 0) not in symbols or not any(r[1] == 23 for r in rels):
                raise ValueError("libc missing local-exec errno")
        if name in ("FIRST", "SECOND"):
            if ((b"local", 1, 3, 0 if name == "FIRST" else 8) not in symbols or
                    (b"code", 1, 10, 0 if name == "FIRST" else 8) not in symbols or
                    (b"seed", 17, 0 if name == "FIRST" else 10, 0) not in symbols or
                    (name == "FIRST" and (b"bias", 1, 10, 4) not in symbols) or
                    (b"tag", 6, 9, 0 if name == "FIRST" else 8) not in symbols or
                    (b"cell", 22, 0 if name == "FIRST" else 9, 0) not in symbols or
                    {symbols[r[2]][0] for r in rels if r[1] == 23} != {b"tag", b"cell"} or
                    not any(s[:3] == (b"step", 2, 1) for s in symbols) or
                    not any(s[:3] == (b"n", 17, 0 if name == "FIRST" else 3) for s in symbols)):
                raise ValueError("incorrect C object linkage")
        if name == "SH":
            if not any(s[:3] == (b"strlen", 18, 0) for s in symbols):
                raise ValueError("shell should need an external strlen")
            image = files["SH.SPK"][224:]
            # A bound local function must not be looked up in the dynamic SDK.
            imports = set(image[4096:8192].rstrip(b"\0").split(b"\0"))
            if b"spawn_io" not in imports or {b"strlen", b"strcmp", b"memcpy", b"memset"} & imports:
                raise ValueError("guest-linked shell has wrong imports")
        expected[key] = blob
        print(f"Guest object {name} {len(text)} code bytes {len(rels)} relocations SHA-256 {sha256(blob).hexdigest()}")
    expected["SEED.O"] = expected["SH.O"]


STATIC_INPUTS = {
    "cc": ["CC.O"],
    "sh": ["SH.O"],
    "mkinit": ["MKINIT.O"],
    "multi": ["FIRST.O", "SECOND.O"],
}
LIBC = ["LIBC.O", "STR.O", "MEM.O", "MEMORY.O"]


def verify_static(files: dict[str, bytes], inputs: dict[str, list[str]]) -> dict[str, bytes]:
    """Reconstruct the loaded text from ET_REL, including PC32, PLT32 and TPOFF32."""
    programs = {}
    for name, units in inputs.items():
        image = files[name.upper() + ".ELF"]
        h = struct.unpack_from("<16sHHIQQQIHHHHHH", image)
        if (h[0] != b"\x7fELF\x02\x01\x01" + bytes(9) or h[1:4] != (2, 62, 1) or
                h[5:] != (64, 0, 0, 64, 56, 5, 0, 0, 0)):
            raise ValueError(f"invalid static ELF header: {name}")
        ro, rx, rw, stack, tls = [struct.unpack_from("<II6Q", image, 64 + i * 56) for i in range(5)]
        text = bytearray()
        literals = bytearray()
        writable = bytearray()
        bss = tls_len = 0
        defs = {}
        references = []
        for unit in ["RUNTIME.O", *units, *LIBC]:
            raw = files[unit]
            data = USER_DATA.get(unit, b"")
            code, pool, zeros, symbols, fixes = object_parts(raw, initialized=data)
            # Fixed alignments for the guest's static SDK objects.
            if [struct.unpack_from("<Q", raw, 64 + 64 * s + 48)[0] for s in (1, 2, 3)] != [16, 1, 8]:
                raise ValueError(f"unexpected static section alignment: {unit}")
            text.extend(bytes(-len(text) % 16))
            bss = (bss + 7) & -8
            if data:
                writable.extend(bytes(-len(writable) % 8))
            offsets = {1: len(text), 2: len(literals), 3: bss, 9: tls_len, 10: len(writable)}
            for sym, info, section, value in symbols:
                if section and info >> 4:
                    if sym in defs:
                        raise ValueError(f"duplicate symbol in {name}: {sym!r}")
                    defs[sym] = (section, offsets[section] + value)
            for place, kind, index, add in fixes:
                sym, info, section, value = symbols[index]
                target = sym if info >> 4 else (section, offsets[section] + value)
                pos = len(text) + place
                if references and pos < references[-1][0] + 4:
                    raise ValueError(f"overlapping fixups: {unit}")
                references.append((pos, kind, target, add))
            text.extend(code)
            literals.extend(pool)
            writable.extend(data)
            bss += zeros
            tls_len += struct.unpack_from("<Q", raw, 64 + 9 * 64 + 32)[0]
        start = (4096 + len(literals) + 4095) & -4096
        end = (start + len(text) + 4095) & -4096
        writable.extend(bytes(-len(writable) % 4096))
        limit = end + len(writable)
        base = 0x400000
        if (h[4] != base + start or defs.get(b"_start") != (1, 0) or len(image) != limit or
                ro != (1, 4, 0, base, base, start, start, 4096) or
                rx != (1, 5, start, h[4], h[4], len(text), len(text), 4096) or
                rw != (1, 6, end, base + end, base + end, len(writable), len(writable) + bss, 4096) or
                stack != (0x6474e551, 6, 0, base, base, 0, 0, 1) or tls_len != (32 if name == "multi" else 8) or
                tls != (7, 4, limit, base + limit, base + limit, 0, tls_len, 8) or
                not any(r[1] == 23 for r in references)):
            raise ValueError(f"invalid static layout: {name}")
        bases = {1: start, 2: 4096, 3: limit, 9: -tls_len, 10: end}
        for pos, kind, target, add in references:
            if isinstance(target, bytes):
                if target not in defs:
                    raise ValueError(f"unresolved symbol in {name}: {target!r}")
                target = defs[target]
            section, offset = target
            if (kind == 23) != (section == 9) or (kind == 4 and section != 1):
                raise ValueError(f"wrong relocation target in {name}")
            value = bases[section] + offset + add
            if kind != 23:
                value -= start + pos
            struct.pack_into("<i", text, pos, value)
        if (any(image[64 + 56 * 5:4096]) or image[4096:start] != literals.ljust(start - 4096, b"\0") or
                image[start:end] != text.ljust(end - start, b"\0") or image[end:] != writable):
            raise ValueError(f"incorrect static bytes or relocation: {name}")
        programs[f"bin/{name}"] = image
        print(f"Guest static {name} {len(image)} bytes SHA-256 {sha256(image).hexdigest()}")
    return programs


def link_static(files: dict[str, bytes], inputs: dict[str, list[str]], work: Path, linker: str) -> None:
    for unit in {"RUNTIME.O", *LIBC, *(unit for units in inputs.values() for unit in units)}:
        (work / unit).write_bytes(files[unit])
    for name, units in inputs.items():
        subprocess.run([linker, "-static", "--no-undefined", "--fatal-warnings",
                        "-T", str(ROOT / "x86_64.ld"), "-o", name + ".elf",
                        "RUNTIME.O", *units, *LIBC], cwd=work, check=True, timeout=30)


def verify_lld(files: dict[str, bytes], binary_dir: Path, linker: str) -> None:
    """Check the public object format using the project's independent ELF linker."""
    with tempfile.TemporaryDirectory(dir=binary_dir.parent) as temp:
        work = Path(temp)
        link_static(files, STATIC_INPUTS, work, linker)
        (work / "SHARED.O").write_bytes(files["SHARED.O"])
        for name, inputs in (("compiler", ["CC.O"]), ("multi", ["FIRST.O", "SECOND.O", "SHARED.O"]),
                             ("shell", ["SH.O", "STR.O", "MEM.O", "MEMORY.O"])):
            output = work / (name + ".elf")
            subprocess.run([linker, "-pie", "-e", "main", "--no-undefined", "--fatal-warnings",
                            "--dynamic-linker=/bin/ld-scene", "-o", str(output),
                            *inputs, str(binary_dir / "scene-c@1.elf")],
                           cwd=work, check=True, timeout=30)
            image = output.read_bytes()
            if image[:7] != b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HH", image, 16) != (3, 62):
                raise ValueError(f"independent link failed: {name}")
        print("LLD linked guest compiler, shell and cross-file objects as PIE and static ELF, plus static mkinit")


def kernel_segments(raw: bytes) -> tuple[int, list]:
    """Require identical boot requests, loaded bytes, BSS and permissions."""
    if len(raw) < 64 + 4 * 56:
        raise ValueError("truncated kernel headers")
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
    if (header[0][:7] != b"\x7fELF\x02\x01\x01" or header[1:4] != (2, 62, 1) or
            header[5] != 64 or header[8:11] != (64, 56, 4)):
        raise ValueError("invalid kernel ELF header")
    segments = []
    next_offset = 4096
    for i, flags in enumerate((4, 5, 4, 6)):
        ph = struct.unpack_from("<II6Q", raw, 64 + 56 * i)
        kind, rights, start, addr, phys, size, memory, alignment = ph
        if (kind != 1 or rights != flags or alignment != 4096 or addr != phys or
                start != next_offset or addr != 0xffffffff80000000 + start - 4096 or
                addr + memory > 1 << 64 or (i < 3 and size != memory) or
                not size or size > memory or start + size > len(raw) or
                (i == 1 and not addr <= header[4] < addr + size)):
            raise ValueError(f"invalid kernel load segment {i}")
        segments.append((ph, raw[start:start + size]))
        next_offset = (start + size + 4095) & -4096
    return header[4], segments


def kernel_inputs(build: Path, *, tests: bool = False) -> list[tuple[Path, str | None]]:
    """Use only the active CMake target, in its actual link order."""
    directory = (build / "kernel" / "CMakeFiles" / "scene-kernel.dir").resolve()
    manifest = build / "kernel" / "kernel-inputs.txt"
    paths = [Path(line).resolve() for line in manifest.read_text(encoding="utf-8").splitlines()]
    names = set()
    native = set()
    # Architecture, bus and test code may all be named pci.c. Resolve
    # the source once for both the guest script and the reference link.
    units = {(src[7:] if src.startswith("kernel/") else "__/" + src): unit
             for unit, (_, _, src) in KERNEL_C.items()}
    result = []
    for path in paths:
        if not path.is_relative_to(directory) or path.suffix not in (".obj", ".o"):
            raise ValueError(f"unexpected object path {path}")
        source = path.with_suffix("")
        relative = source.relative_to(directory).as_posix()
        unit = units.get(relative)
        result.append((path, unit))
        if tests and (relative.startswith("src/tests/") and source.suffix == ".c" or
                      relative in ("src/arch/x86_64/thread_test.asm", "src/arch/x86_64/parallel_test.asm",
                                   "src/arch/x86_64/preempt_test.asm", "src/arch/x86_64/process_test.asm",
                                   "src/arch/x86_64/ipc_test.asm")):
            continue
        if source.suffix == ".c":
            if unit is None:
                raise ValueError(f"kernel source missing from the SDK: {relative}")
            if unit in native:
                raise ValueError(f"duplicate kernel unit {relative}")
            native.add(unit)
            continue
        if source.suffix != ".asm" or source.stem not in KERNEL_ASM or source.stem in names:
            raise ValueError(f"unexpected kernel input {source}")
        names.add(source.stem)
    if names != KERNEL_ASM.keys() or native != KERNEL_C.keys() or len(paths) > 128:
        raise ValueError("incomplete or oversized kernel input set")
    return result


def archive_member(name: str, raw: bytes) -> bytes:
    header = f"{name + '/':<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{len(raw):<10}".encode("ascii")
    return header + b"\x60\n" + raw + (b"\n" if len(raw) % 2 else b"")


# These are ordinary /bin programs. Keep optional SDK files out of the
# runtime manifest, and reuse sources already shipped with the base SDK.
USER_PROGRAMS = ("cc", "sh", "mkinit", "init", "cat", "echo", "ls", "pwd", "upper", "wc",
                 "abi", "cpu", "lspci", "sleep", "mkdir", "rmdir", "rm", "mv", "cp", "play",
                 "net", "netd", "counter")
# Fixed input order for each executable. The user memory and UTF-8 objects
# use independent output paths so either SDK script can run first.
USER_LIBS = {
    "copy": "libc/copy.c", "netlib": "libc/net.c", "dns": "libc/dns.c",
    "ipv4": "network/ipv4.c", "dhcp": "network/dhcp.c", "nservice": "network/service.c",
    "tcp": "network/tcp.c", "stream": "network/stream.c",
    "theme": "libc/theme.c", "clip": "libc/clipboard.c", "uutf8": "common/text/utf8.c",
}
USER_DEPS = {
    "cp": ("copy",),
    "net": ("netlib", "dns"),
    "netd": ("ipv4", "dhcp", "nservice", "tcp", "stream"),
    "counter": ("theme", "clip", "uutf8"),
}
INIT_TESTS = {
    "network": ("inet", "SCENEOS_NETWORK_SELF_TEST", "net_test"),
    "audio": ("iaudio", "SCENEOS_AUDIO_SELF_TEST", "audio_test"),
    "files": ("ifiles", "SCENEOS_FILES_SELF_TEST", "files"),
    "shell": ("ishell", "SCENEOS_SHELL_SELF_TEST", "commands"),
    "packages": ("ipkg", "SCENEOS_PACKAGE_SELF_TEST", "package_test"),
}

# Output name -> (ordinary program, test configuration). The network test
# needs both ends of the test-only STOP exchange, never the ordinary daemon.
USER_VARIANTS = {name: ("init", label) for label, (name, _, _) in INIT_TESTS.items()}
USER_VARIANTS["tnetd"] = ("netd", "network")


def user_inputs(name: str) -> list[str]:
    source, _ = USER_VARIANTS.get(name, (name, ""))
    return [unit.upper() + ".O" for unit in (name, *USER_DEPS.get(source, ()))]


def user_commands(name: str) -> list[str]:
    source, test = USER_VARIANTS.get(name, (name, ""))
    if source == "cc":
        path = "/share/cc.c"
    elif source in (*COMMANDS, "mkinit"):
        path = f"/share/sdk/src/{source}.c"
    else:
        path = f"/share/sdk/src/programs/{source}.c"
    flags = "" if source in ("cc", "sh", "mkinit") else " -ffreestanding"
    if test:
        flags += " -D " + INIT_TESTS[test][1]
    units = " ".join("/data/" + unit.lower() for unit in user_inputs(name))
    return [f"cc -c {path} /data/{name}.o{flags}",
            f"cc -static /data/{name}.elf /data/runtime.o {units} /data/libc.o /data/string.o /data/umem.o /data/umema.o"]


def user_sdk() -> dict[str, bytes]:
    result = {}
    commands = [
        "cc -a /share/sdk/src/runtime.asm /data/runtime.o",
        "cc -c /share/sdk/src/runtime.c /data/libc.o",
        "cc -c /share/sdk/src/string.c /data/string.o",
        "cc -c /share/sdk/src/memory.c /data/umem.o",
        "cc -a /share/sdk/src/memory.asm /data/umema.o",
    ]
    for header in ("path_tool.h", "transfer_tool.h", "copy.h", "net.h", "clipboard.h", "window.h", "buttons.h"):
        result[f"share/sdk/kernel/include/{header}"] = (ROOT / "include" / header).read_bytes()
    for path in ("desktop/exit.h", "network/protocol.h", "network/wire.h", "network/stack.h", "network/tcp.h"):
        result[f"share/sdk/src/{path}"] = (ROOT / path).read_bytes()
    for unit, path in USER_LIBS.items():
        source_root = ROOT.parent if path.startswith("common/") else ROOT
        result[f"share/sdk/src/{path}"] = (source_root / path).read_bytes()
        commands.append(f"cc -c /share/sdk/src/{path} /data/{unit}.o -ffreestanding")
    paths = []
    for name in USER_PROGRAMS:
        if name not in (*COMMANDS, "mkinit", "cc"):
            result[f"share/sdk/src/programs/{name}.c"] = (ROOT / f"programs/{name}.c").read_bytes()
        commands.extend(user_commands(name))
        paths.extend((f"bin/{name}", f"/data/{name}.elf"))
    result["share/sdk/user.sh"] = ("\n".join(commands) + "\n").encode("ascii")
    result["share/sdk/user.map"] = newc.manifest(paths)
    return result


def user_variants() -> list[str]:
    return [line for name in USER_VARIANTS for line in user_commands(name)]


def check_user_libraries(files: dict[str, bytes]) -> None:
    dependencies = {
        "NETLIB.O": "request_call service_pid", "DNS.O": "scene_random udp_receive tcp_read",
        "IPV4.O": "dhcp_input echo_input tcp_input udp_input", "DHCP.O": "arp_reset datagram service_reset",
        "NSERVICE.O": "request_peer request_reply tcp_reset tcp_step", "TCP.O": "ip_send scene_random tcp_allocate",
        "STREAM.O": "new_handle respond tcp_output", "CLIP.O": "scene_utf8_feed send_message",
    }
    for key, imports in dependencies.items():
        code, _, _, symbols, fixes = object_parts(files[key], initialized=USER_DATA.get(key, b""))
        calls = {symbols[i][0] for _, kind, i, _ in fixes if kind == 4 and symbols[i][2] == 0}
        if not set(imports.encode("ascii").split()) <= calls:
            raise ValueError(f"missing library calls in {key}")
        if key == "NSERVICE.O":
            if ((b"ephemeral", 1, 10, 0) not in symbols or
                    sum(kind == 2 and symbols[i][0] == b"ephemeral" for _, kind, i, _ in fixes) != 3):
                raise ValueError("invalid UDP ephemeral port state")
        if key in ("TCP.O", "NSERVICE.O"):
            check_instructions(code, symbols, "network/tcp.c" if key == "TCP.O" else "network/service.c", key)


def verify_users(
    files: dict[str, bytes], build: Path, linker: str
) -> tuple[dict[str, bytes], dict[str, dict[str, bytes]]]:
    """Check the SDK outputs before any of them replace a boot program."""
    for user, kernel in (("UMEM.O", "MEM.O"), ("UMEMA.O", "MEMORY.O"), ("UUTF8.O", "UTF8.O")):
        if files[user] != files[kernel]:
            raise ValueError(f"kernel and user builds of shared code differ: {user}")
    inputs = {name: user_inputs(name) for name in (*USER_PROGRAMS, *USER_VARIANTS)}
    objects = {**files, "STR.O": files["STRING.O"], "MEM.O": files["UMEM.O"], "MEMORY.O": files["UMEMA.O"]}
    required = {
        "cat": "open read close", "echo": "write_all strlen memcpy", "ls": "listdir_ex stat",
        "pwd": "getcwd", "upper": "read write_all", "wc": "read puts strcmp",
        "abi": "scene_abi_query", "cpu": "scene_set_affinity spawn_io waitpid", "lspci": "pci_info",
        "sleep": "sleep_until", "mkdir": "mkdir", "rmdir": "rmdir", "rm": "unlink",
        "mv": "rename", "cp": "copy_file", "copy": "fs_guarded publish",
        "net": "net_info net_ping net_resolve udp_send udp_receive tcp_accept tcp_read tcp_write tcp_shutdown",
        "netd": "scene_set_affinity request_next dhcp_step ethernet_input service_call service_step",
        "counter": "send_message receive_message clipboard_reply transfer_append",
        "play": "audio_open audio_write audio_drain audio_close",
    }
    required["tnetd"] = required["netd"]
    paths = {"init": []}
    paths.update({name: [b"/bin/" + test.encode("ascii")] for name, _, test in INIT_TESTS.values()})
    for name in paths:
        required[name] = "getpid getppid spawn waitpid service_pid request_call"
    for name, dependencies in required.items():
        code, pool, _, symbols, fixes = object_parts(files[name.upper() + ".O"])
        calls = {symbols[i][0] for _, kind, i, _ in fixes if kind == 4 and symbols[i][2] == 0}
        entry = b"copy_file" if name == "copy" else b"main"
        if (not code or not any(s[:3] == (entry, 18, 1) for s in symbols) or
                not set(dependencies.encode("ascii").split()) <= calls):
            raise ValueError(f"missing program entry or dependencies: {name}")
        if name in ("netd", "tnetd"):
            test = name == "tnetd"
            if ((b"STOP" in pool.split(b"\0")) != test or (b"memcmp" in calls) != test or
                    (b"request_reply" in calls) != test):
                raise ValueError(f"incorrect netd selection: {name}")
        if name in paths:
            commands = [p for p in pool.split(b"\0") if p.startswith(b"/bin/")]
            if commands != [b"/bin/sh", b"/bin/init", b"/bin/echo", *paths[name], b"/bin/desktop"]:
                raise ValueError(f"incorrect init selection: {name}")
    check_user_libraries(files)
    programs = verify_static(objects, inputs)
    with tempfile.TemporaryDirectory(dir=build) as temp:
        link_static(objects, inputs, Path(temp), linker)
    variants = {}
    for name, (source, test) in USER_VARIANTS.items():
        variants.setdefault(test, {})[f"bin/{source}"] = programs.pop(f"bin/{name}")
    print(f"Verified static instructions, relocations and LLD links for {len(programs)} programs "
          f"and {len(USER_VARIANTS)} test variants")
    return programs, variants


def kernel_sdk(build: Path) -> dict[str, bytes]:
    """Generate a source-only kernel SDK in the exact CMake target order."""
    result = {}
    commands = []
    inputs = []
    macros = entry_defines(build)
    if macros - {LAPIC}:
        raise ValueError("kernel SDK requires a normal entry configuration")
    for path, unit in kernel_inputs(build):
        source = path.with_suffix("")
        if unit is not None:
            src, obj, original = KERNEL_C[unit]
            result[f"share/sdk/src/{src}"] = (ROOT.parent / original).read_bytes()
            inputs.append("/data/" + obj.lower())
            commands.append(compile_command(unit, obj, *(macros if unit == "main.c" else ())))
        else:
            name = source.stem
            inputs.append("/data/" + KERNEL_ASM[name].lower())
            src = "memory" if name == "memory" else "kernel/" + name
            commands.append(f"cc -a /share/sdk/src/{src}.asm {inputs[-1]}")
    if len(set(inputs)) != len(inputs) or len(inputs) != len(KERNEL_C) + len(KERNEL_ASM):
        raise ValueError("duplicate or missing kernel outputs")
    result["share/sdk/kernel/include/limine.h"] = (ROOT.parent / "third_party/limine/limine.h").read_bytes()
    result["share/sdk/kernel.rsp"] = ("\n".join(inputs) + "\n").encode("ascii")
    commands.append("cc -kernel /data/kernel.elf @/share/sdk/kernel.rsp")
    result["share/sdk/kernel.sh"] = ("\n".join(commands) + "\n").encode("ascii")
    result["share/sdk/kernel/include/casefold.h"] = (ROOT.parent / "third_party/text/casefold.h").read_bytes()
    for header in ("kernel/include/scene/fat32.h", "kernel/include/scene/vfs.h", "kernel/include/scene/program.h",
                   "kernel/include/scene/boot.h", "kernel/include/scene/framebuffer.h", "include/scene/utf8.h",
                   "kernel/include/scene/paging.h", "kernel/include/scene/physical.h", "kernel/include/scene/descriptors.h",
                   "kernel/include/scene/irq.h", "kernel/include/scene/arch.h", "include/scene/keys.h",
                   "kernel/include/scene/input.h", "kernel/include/scene/wait.h", "kernel/include/scene/timer.h",
                   "kernel/include/scene/ps2_controller.h", "kernel/include/scene/ps2_keyboard.h",
                   "kernel/include/scene/ps2_mouse.h", "kernel/include/scene/serial.h",
                   "kernel/include/scene/thread.h", "kernel/include/scene/log.h", "kernel/include/scene/console.h",
                   "kernel/include/scene/clock.h", "kernel/include/scene/local_timer.h", "kernel/include/scene/cpu.h",
                   "kernel/include/scene/address_space.h", "kernel/include/scene/timer_queue.h",
                   "kernel/include/scene/slab.h", "kernel/include/scene/heap.h",
                   "kernel/include/scene/image.h", "kernel/include/scene/text_input.h",
                   "kernel/include/scene/exceptions.h", "kernel/include/scene/interrupts.h",
                   "kernel/include/scene/block.h", "kernel/include/scene/ata.h",
                   "kernel/include/scene/ahci.h", "kernel/include/scene/virtio_block.h",
                   "kernel/include/scene/entropy.h", "kernel/include/scene/nic.h",
                   "kernel/include/scene/audio.h", "kernel/include/scene/usb.h",
                   "kernel/include/scene/display.h", "kernel/include/scene/virtio_gpu.h",
                   "kernel/include/scene/pci.h", "kernel/include/scene/pci_driver.h",
                   "include/scene/newc.h", "include/scene/keymap.h", "kernel/include/scene/process.h"):
        result[f"share/sdk/{header}"] = (ROOT.parent / header).read_bytes()
    for header in ("memory/guard.h", "memory/space_internal.h", "arch/x86_64/cpuid.h",
                   "core/request_internal.h", "memory/regions.h", "tests/program.h",
                   "arch/x86_64/smp.h", "arch/x86_64/apic.h", "arch/x86_64/acpi.h", "arch/x86_64/madt.h",
                   "tests/address_space.h", "tests/smp.h", "tests/physical.h", "tests/heap.h", "tests/thread.h",
                   "tests/thread_preempt.h", "tests/thread_idle.h", "tests/thread_wait.h", "tests/process.h",
                   "tests/text_input.h", "tests/local_timer.h", "tests/pci.h", "tests/block.h", "tests/ipc.h",
                   "drivers/pci_internal.h", "drivers/virtio_pci.h",
                   "drivers/ethernet.h", "core/ipc_internal.h", "drivers/hda.h",
                   "drivers/xhci.h", "drivers/input/usb_hid.h", "drivers/input/key_state.h",
                   "drivers/virgl.h", "fs/fat_name.h", "fs/fat_transaction.h",
                   "arch/x86_64/user.h", "core/process_internal.h", "core/clock_internal.h",
                   "core/thread_internal.h", "core/thread_private.h",
                   "core/local_timer_math.h", "core/local_timer_internal.h"):
        result[f"share/sdk/src/kernel/{header}"] = (ROOT.parent / "kernel/src" / header).read_bytes()
    for header in ("guard.h", "slab_internal.h", "regions.h"):
        result[f"share/sdk/src/kernel/{header}"] = (ROOT.parent / "kernel/src/memory" / header).read_bytes()
    for header in ("key_state.h", "ps2_keyboard_protocol.h", "ps2_mouse_protocol.h"):
        result[f"share/sdk/src/kernel/{header}"] = (ROOT.parent / "kernel/src/drivers/input" / header).read_bytes()
    for header in ("clock_math.h", "clock_internal.h", "local_timer_math.h", "local_timer_internal.h"):
        result[f"share/sdk/src/kernel/{header}"] = (ROOT.parent / "kernel/src/core" / header).read_bytes()
    for header in ("acpi.h", "apic.h", "madt.h", "cpuid.h", "tsc.h"):
        result[f"share/sdk/src/kernel/{header}"] = (ROOT.parent / "kernel/src/arch/x86_64" / header).read_bytes()
    return result


def devices_test(build: Path, clang: str) -> dict[str, bytes]:
    """Link actual Clang callers and callees into the guest's user-mode driver test."""
    source = ROOT / "compiler/tests/devices.c"
    with tempfile.TemporaryDirectory(dir=build) as temp:
        target = Path(temp) / "peer.o"
        subprocess.run([clang, "--target=x86_64-unknown-none-elf", "-ffreestanding", "-std=c17",
                        "-Ikernel/include", "-Ikernel/src/drivers/input", "-Iinclude", "-Wall", "-Wextra",
                        "-Werror", "-O1", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
                        "-fno-ident", "-fno-addrsig", "-mno-red-zone", "-c", str(source), "-o", str(target)],
                       cwd=ROOT.parent, check=True, timeout=30)
        # A fixed assembly input keeps the malformed-section test independent
        # of the constants a particular Clang version chooses to pool.
        probe = Path(temp) / "pool.o"
        subprocess.run([clang, "--target=x86_64-unknown-none-elf", "-x", "assembler", "-c", "-", "-o", str(probe)],
                       input=b'.section .rodata.cst16,"aM",@progbits,16\n.zero 16\n', check=True, timeout=30)
        pool = probe.read_bytes()
        bad = bytearray(pool)
        table = struct.unpack_from("<Q", pool, 40)[0]
        section = next(i for i in range(struct.unpack_from("<H", pool, 60)[0])
                       if struct.unpack_from("<Q", pool, table + i * 64 + 8)[0] == 18)
        struct.pack_into("<Q", bad, table + section * 64 + 32, 15)
        return {"share/sdk/src/kernel/devices.c": source.read_bytes(), "share/peer.o": target.read_bytes(),
                "share/pool.o": pool, "share/badpool.o": bytes(bad)}


def invalid_maps() -> list[bytes]:
    target = b"share/new\n"
    pair = target + b"/bin/init\n"
    return [
        b"", target, pair + target, pair + pair, b"share/missing\n/bin/init\n",
        target + b"\n", b"\n" + pair, target + b"/data/f\0ile\n", target + b"/data/f\r",
        target + b"../file", target + b"/data//f", target + b"/data/../f",
        target + b"/data/./f", target + b"/data/f/", target + b"/data/a\\b",
        target + b"/data/\tf", target + b"/data/\x7f", target + b"@/share/tiny.map",
        target + b"/" + b"a" * 1023, pair.ljust(newc.LIST_LIMIT + 1, b"x"),
    ]


def capacity_map() -> list[tuple[str, str]]:
    """Reach the map byte and file limits together. Every data path is a replacement."""
    rows = [("bin/init", "/bin/init")]
    rows.extend((f"share/{i:03}", "/share/empty") for i in range(1, newc.FILES))
    rows[-1] = (rows[-1][0], "/share/tiny.lst")
    left = newc.LIST_LIMIT - sum(len(name) + len(path) + 2 for name, path in rows)
    if left < 0:
        raise ValueError("insufficient map capacity")
    for i in range(1, len(rows)):
        name, path = rows[i]
        extra = min(left, newc.NAME_LIMIT - 1 - len(name))
        rows[i] = (name + "x" * extra, path)
        left -= extra
    if left:
        raise ValueError("unable to reach map capacity")
    return rows


def archive_lists() -> dict[str, bytes]:
    """Exercise manifest parsing independently of the host's sorted boot list."""
    init = b"bin/init\n"
    invalid = [
        b"bin/sh\n", init + init, init + b"share/file\nshare/file/child\n",
        init + b"share/file/child\nshare/file\n", init + b"share/../x\n",
        init + b"/bin/sh\n", init + b"data/file\n", init + b"share//x\n",
        init + b"share/bad\0name\n", init + b"share/dir\\name\n",
        init + b"share/" + b"x" * (newc.NAME_LIMIT - 6) + b"\n",
        init + b"".join(f"share/a{i}\n".encode("ascii") for i in range(newc.FILES)),
        init + b"".join(f"share/a{i}/v\n".encode("ascii") for i in range(newc.DIRECTORIES - 1)),
        init + b"\n", init + b"x" * (newc.LIST_LIMIT + 1 - len(init)),
    ]
    result = {f"share/reject{i}.lst": data for i, data in enumerate(invalid)}
    result["share/tiny.lst"] = b"share/new\r\nbin/init\nshare/empty"
    result["share/empty"] = b""
    for i, data in enumerate(invalid_maps()):
        result[f"share/reject{i}.map"] = data
    result["share/tiny.map"] = "share/new\r\n/data/新 文件\r\nbin/init\n/bin/init".encode()
    rows = capacity_map()
    result["share/max.lst"] = newc.manifest([name for name, _ in reversed(rows)])
    result["share/max.map"] = newc.manifest([item for row in rows for item in row])
    # Cross the single file limit with two independent includes. The
    # nested include must resolve relative to its own parent.
    result["share/demo/entry.c"] = (
        b'#include "sub/first.h"\n#include "second.h"\n'
        b'int main(void){return VALUE == 42 ? puts("nested source verified") : 1;}\n')
    result["share/demo/sub/first.h"] = b" " * 70000 + b'\n#include "second.h"\n'
    result["share/demo/sub/second.h"] = b"#define FIRST_VALUE 40\n"
    result["share/demo/second.h"] = b" " * 70000 + b"\n#define VALUE (FIRST_VALUE + 2)\n"
    result["share/demo/err.c"] = b'#include "sub/error.h"\nint main(void){return 0;}\n'
    result["share/demo/sub/error.h"] = b"\nint wrong(void){return absent;}\n"
    result["share/demo/splice.c"] = b"int f(void){return \\\r\nnot_present;}\n"
    result["share/demo/cont.c"] = (
        b'#define ADD(x,y) ((x) + \\\r\n(y))\r\n_Static_assert(ADD(1,2)==3,"yes");\r\n'
        b'static const char line[4]="12" "34";\n'
        b'int main(void){char s[3]="ab" "c";return line[3]==52 && s[2]==99 ? puts("exact arrays verified") : 1;}\n')
    result["share/sdk/src/kernel/escape.c"] = b'#include "../../include/scene.h"\n'
    result["share/sdk/src/kernel/parent.c"] = (
        b'#include "../flag.h"\n'
        b'#if defined(NEVER) && defined(FROM_HEADER)\n#error\n'
        b'#elif defined(ONE) || defined(NEVER) && !defined(FROM_HEADER)\n'
        b'_Static_assert(ONE + FROM_HEADER == 42, "wrong macro value");\n'
        b'#else\n#error\n#endif\n')
    result["share/sdk/src/flag.h"] = b"#define FROM_HEADER 41\n"
    return result


def fill_archive(programs: dict[str, bytes]) -> None:
    """Fill both boot index limits on the SDK test boot only."""
    name = "share/full.lst"
    programs[name] = b""
    slots = newc.FILES - len(programs)
    directories = newc.directories(programs)
    missing = newc.DIRECTORIES - len(directories)
    if slots < 0 or missing < 0 or (missing and not slots):
        raise ValueError("insufficient space for SDK capacity fixture")
    # The growing SDK can leave fewer free file slots than implicit
    # directories. Distribute the missing levels over distinct subtrees.
    root = "share/capacity/" if missing else "share/"
    levels, deeper = divmod(max(0, missing - 1), slots or 1)
    for i in range(slots):
        depth = levels + int(i < deeper)
        prefix = root + (f"d{i:03}/" + "d/" * (depth - 1) if depth else "")
        if len(prefix) + 4 >= newc.NAME_LIMIT:
            raise ValueError("SDK capacity fixture would exceed the path limit")
        leaf = f"x{i:03}"
        path = prefix + leaf.ljust(newc.NAME_LIMIT - 1 - len(prefix), "a")
        if path in programs:
            raise ValueError("SDK capacity fixture would replace an existing file")
        programs[path] = i.to_bytes(4, "little")
    if len(programs) != newc.FILES or len(newc.directories(programs)) != newc.DIRECTORIES:
        raise ValueError("SDK capacity fixture did not fill both archive limits")
    programs[name] = newc.manifest(sorted(programs, reverse=True))


def kernel_cases(units: dict[str, bytes], response: bytes) -> tuple[dict[str, bytes], str]:
    """Exercise list boundaries and change one exception field per negative link."""
    raw = units["exceptions"]
    table = struct.unpack_from("<Q", raw, 64 + 10 * 64 + 24)[0]
    result = {"share/short.a": b"!<arch>\n" + b" " * 56}
    paths = response.decode("ascii").splitlines()
    count = len(paths)
    if count != len(KERNEL_C) + len(KERNEL_ASM) or any(not path.startswith("/data/") for path in paths):
        raise ValueError("kernel response must contain only guest outputs")
    first, last = paths.index("/data/desc.o"), paths.index("/data/except.o")
    if not 0 < first < last < len(paths) - 1 or paths[first:last] != ["/data/desc.o", "/data/context.o"]:
        raise ValueError("unexpected kernel assembly order")
    # Keep the successful multiple-member ar link independent of the ordinary SDK.
    result["share/gates.a"] = (b"!<arch>\n" + archive_member("desc.o", units["descriptors"]) +
                               archive_member("context.o", units["context"]))
    result["share/start.rsp"] = "\n".join(paths[:first]).encode("ascii")
    result["share/end.rsp"] = ("\r\n".join(paths[last + 1:]) + "\r\n").encode("ascii")
    command = "cc -kernel /data/kernel.elf @/share/start.rsp " + " ".join(paths[first:last + 1]) + " @/share/end.rsp"
    # At 128 paths, an extra archive member must fail the separate member
    # limit before the duplicate definitions inside the archive are read.
    prefix = b"/data/table.o\n" + b"/data/empty.o\n" * (126 - count)
    result["share/extra.rsp"] = prefix + b"/data/empty.o\n"
    result["share/member.rsp"] = prefix + b"/share/pair.a\n"
    result["share/pair.a"] = b"!<arch>\n" + archive_member("first.o", raw) + archive_member("second.o", raw)
    result["share/many.rsp"] = b"/data/mem.o\n" * 129
    result["share/zero.rsp"] = b"/data/mem.o\0suffix"
    result["share/long.rsp"] = b"/" + b"x" * 1023
    result["share/cr.rsp"] = b"/data/mem.o\r"
    for name, fmt, pos, value in (("type", "I", table + 8, 99),
                                  ("index", "I", table + 12, 0xffffffff),
                                  ("span", "Q", table, 32 * 8 - 4),
                                  ("overlap", "Q", table + 24, 4),
                                  ("range", "q", table + 16, 0x7fffffff),
                                  ("overflow", "q", table + 16, 0x80000000),
                                  ("writable", "Q", 64 + 2 * 64 + 8, 3)):
        damaged = bytearray(raw)
        struct.pack_into("<" + fmt, damaged, pos, value)
        result[f"share/{name}.o"] = bytes(damaged)
    return result, command


# CMake harnesses can instrument more than one production translation unit.
# Use the same per-source selections when compiling and checking the objects.
SLAB_CHECK = "SCENEOS_CHECK_PROGRAM_SLABS"
TEST_OBJECTS = {
    "programs": {"paging.c": ("PTPROG.O", "SCENEOS_PROGRAM_SELF_TEST"),
                 "program.c": ("PROGTEST.O", "SCENEOS_PROGRAM_SELF_TEST")},
    "address-space": {"paging.c": ("PTSPACE.O", "SCENEOS_SPACE_SELF_TEST")},
    "smp": {"thread.c": ("THRSMP.O", "SCENEOS_SMP_SELF_TEST")},
    "exception": {"exceptions.c": ("IDTIST.O", "SCENEOS_EXCEPTION_SELF_TEST")},
    "pic": {"interrupts.c": ("INTSPIC.O", "SCENEOS_FORCE_PIC")},
    "pci": {"arch/pci.c": ("PCITEST.O", "SCENEOS_PCI_SELF_TEST")},
    "block": {"block.c": ("BLKTEST.O", "SCENEOS_BLOCK_SELF_TEST")},
    "audio": {"audio.c": ("AUDTEST.O", "SCENEOS_AUDIO_SELF_TEST"),
              "program.c": ("PROGAUD.O", SLAB_CHECK, "SCENEOS_AUDIO_SELF_TEST")},
    "files": {"vfs.c": ("VFILES.O", "SCENEOS_FILES_SELF_TEST"),
              "program.c": ("PROGFILE.O", SLAB_CHECK, "SCENEOS_FILES_SELF_TEST")},
    "shell": {"vfs.c": ("VSHELL.O", "SCENEOS_SHELL_SELF_TEST"),
              "program.c": ("PROGSH.O", SLAB_CHECK, "SCENEOS_SHELL_SELF_TEST")},
    "ipc": {"ipc.c": ("IPCTEST.O", "SCENEOS_IPC_SELF_TEST")},
    "network": {"program.c": ("PROGNET.O", SLAB_CHECK, "SCENEOS_NETWORK_SELF_TEST")},
    "packages": {"program.c": ("PROGSLAB.O", SLAB_CHECK)},
}


# Each boot that changes kmain needs the original entry compiled with the
# matching scheduler and self-test.
LAPIC = "SCENEOS_USE_LAPIC_SCHEDULER"
ENTRY_TESTS = {
    "physical": ("KPHYS.O", "SCENEOS_PHYSICAL_SELF_TEST"),
    "address-space": ("KSPACE.O", "SCENEOS_SPACE_SELF_TEST"),
    "heap": ("KHEAP.O", "SCENEOS_HEAP_SELF_TEST"),
    "threads": ("KTHREAD.O", "SCENEOS_THREAD_SELF_TEST"),
    "thread-preempt": ("KPREEMPT.O", "SCENEOS_THREAD_PREEMPT_SELF_TEST"),
    "thread-idle": ("KIDLE.O", "SCENEOS_THREAD_IDLE_SELF_TEST"),
    "smp": ("KSMP.O", "SCENEOS_SMP_SELF_TEST"),
    "process": ("KPROCESS.O", "SCENEOS_PROCESS_SELF_TEST"),
    "thread-wait": ("KWAIT.O", "SCENEOS_THREAD_WAIT_SELF_TEST"),
    "text-input": ("KTEXT.O", "SCENEOS_TEXT_INPUT_SELF_TEST"),
    "exception": ("KEXCEPT.O", "SCENEOS_EXCEPTION_SELF_TEST"),
    "page-fault": ("KFAULT.O", "SCENEOS_PAGE_FAULT_SELF_TEST"),
    "thread-guard": ("KGUARD.O", "SCENEOS_THREAD_GUARD_SELF_TEST"),
    "lapic-timer": ("KTIMER.O", "SCENEOS_LOCAL_TIMER_SELF_TEST"),
    "pci": ("KPCI.O", "SCENEOS_PCI_SELF_TEST"),
    "block": ("KBLOCK.O", "SCENEOS_BLOCK_SELF_TEST"),
    "ipc": ("KIPC.O", "SCENEOS_IPC_SELF_TEST"),
}


def entry_object(test: str, lapic: bool) -> tuple[str, ...]:
    item = ENTRY_TESTS.get(test, (KERNEL_C["main.c"][1],))
    if test == "smp" or (lapic and test != "lapic-timer"):
        return (*item, LAPIC)
    return item


def entry_defines(build: Path) -> set[str]:
    """Restrict the configured target definitions to those used by main.c."""
    source = (ROOT.parent / KERNEL_C["main.c"][2]).read_text(encoding="utf-8")
    names = set(re.findall(r"\bSCENEOS_[A-Z_]+\b", source))
    configured = (build / "kernel/kernel-defines.txt").read_text(encoding="utf-8").splitlines()
    return {name for name in names if name + "=1" in configured}


def test_objects(lapic: bool) -> dict[str, dict[str, tuple[str, ...]]]:
    variants = {label: units.copy() for label, units in TEST_OBJECTS.items()}
    for label in ENTRY_TESTS:
        variants.setdefault(label, {})["main.c"] = entry_object(label, lapic)
    return variants


def compile_command(unit: str, output: str, *macros: str) -> str:
    flags = "".join(f" -D {name}" for name in macros)
    return f"cc -c /share/sdk/src/{KERNEL_C[unit][0]} /data/{output.lower()} -ffreestanding{flags}"


def variant_commands(lapic: bool) -> list[str]:
    return [compile_command(unit, *args) for group in test_objects(lapic).values() for unit, args in group.items()]


def check_instructions(code: bytes, symbols: list, source: str, key: str) -> None:
    checks = {
        "network/service.c": {
            bytes.fromhex("48 b8 ff ff ff 7f 00 00 00 00"): [b"new_handle", b"open_socket"],
        },
        "network/tcp.c": {
            bytes.fromhex("48 b8 ff ff ff 7f 00 00 00 00"): [b"before"],
        },
        "limine_boot.c": {
            # Load goto_address at +16. Publish extra_argument at +24 before the new entry.
            bytes.fromhex("48 8d 85 e8 ff ff ff 48 8b 00 48 05 10 00 00 00 48 8b 00 50 "
                          "48 b8 00 00 00 00 00 00 00 00 48 89 c1 58 48 39 c8 0f 95 c0"): [b"scene_boot_start_cpu"],
            bytes.fromhex("48 05 18 00 00 00 50 48 8d 85 f0 ff ff ff 48 8b 00 59 48 89 01 "
                          "48 8d 85 e8 ff ff ff 48 8b 00 48 05 10 00 00 00 50 48 8d 05 00 00 00 00 "
                          "59 48 89 01"): [b"scene_boot_start_cpu"],
        },
        "main.c": {
            b"\xe8\0\0\0\0\xcc": [b"kmain"] if key == ENTRY_TESTS["exception"][0] else [],
        },
        "xhci.c": {
            b"\xf0\x48\x0f\xc1\x01": [b"interrupt"],
            b"\x0f\xae\xf0": [b"xhci_start", b"enqueue", b"take"],
            b"\x59\x89\x01\x0f\xae\xf0": [b"enqueue", b"take"],
        },
        "hda.c": {
            b"\xf0\x0f\xb1\x39": [b"interrupt"],
            b"\xf0\x48\x0f\xc1\x01": [b"interrupt"],
            b"\x59\x89\x01\x0f\xae\xf0": [b"hda_start"],  # INTCTL, MFENCE
            b"\x59\x66\x89\x01": ([b"verb"] * 4 + [b"discover"] * 2 + [b"hda_stop"] +
                                    [b"hda_start"] * 5 + [b"hda_open"]),
        },
        "audio.c": {
            b"\x0f\xae\xf8": [b"mix"],
            b"\x59\x66\x89\x01": [b"mix", b"mix"],
        },
        "virtio_net.c": {
            bytes.fromhex("48 05 58 00 00 00 48 8b 00"): [b"interrupts"],
        },
        "e1000.c": {
            # Both descriptor layouts put the byte-sized status at offset 12.
            bytes.fromhex("48 05 0c 00 00 00 48 0f b6 00"): [b"receive", b"transmit"],
            b"\x0f\xae\xf0": [b"start", b"receive", b"transmit"],
        },
        "nic.c": {
            b"\xff\xd0": [b"scene_nic_start", b"scene_nic_stop", b"receive", b"transmit", b"transmit",
                          b"scene_nic_call", b"scene_nic_call"],
        },
        "virtio_pci.c": {
            b"\xf0\x48\x0f\xc1\x01": [b"interrupt"],
            b"\x59\x66\x89\x01\x0f\xae\xf8": [b"virtio_queue_init"],  # flags, SFENCE
            b"\x59\x66\x89\x01\x0f\xae\xf0": [b"virtio_submit"],  # available.index, MFENCE
            # used.index is a 16-bit load at ring offset 584 + 2.
            bytes.fromhex("48 05 48 02 00 00 48 05 02 00 00 00 48 0f b7 00"):
                [b"virtio_ready", b"virtio_take"],
        },
        "ahci.c": {
            b"\x0f\xae\xf0": [b"launch", b"issue"],
            b"\x0f\xae\xe8": [b"issue"],
            b"\xf0\x0f\xb1\x39": [b"interrupt"],
            b"\xf0\x48\x0f\xc1\x01": [b"interrupt"],
        },
        "arch/pci.c": {
            b"\x48\x89\xc2\xed\x89\xc0\x59\x89\x01": [b"in32"],
            b"\x48\x89\xc2\x58\xef": [b"out32"],
            b"\x48\x89\xc2\x58\x66\xef": [b"pci_set16"],
        },
        "ata.c": {
            b"\x48\x89\xc2\xec\x48\x0f\xb6\xc0": [b"in8"],
            b"\x48\x89\xc2\x58\xee": [b"out8"],
            b"\x48\x89\xc2\x66\xed\x48\x0f\xb7\xc0": [b"read_sector"],
            b"\x48\x89\xc2\x58\x66\xef": [b"write_one"],
        },
        "paging.c": {
            b"\x0f\x20\xd8": [b"scene_paging_init"],
            b"\x0f\x22\xd8": [b"scene_paging_take_ownership", b"scene_space_switch"],
            b"\x0f\x01\x38": [b"map_page"],
        },
        "smp.c": {
            b"\x0f\x20\xd8": [b"scene_cpu_init"],
            b"\x0f\x01\x38": [b"scene_arch_poll_invalidation", b"scene_smp_invalidate"],
            b"\x0f\xae\xf8": [b"scene_arch_store_fence", b"scene_cpu_run_all"],
            b"\x59\x86\x01": [b"scene_cpu_run_all"],  # store pending with XCHG byte
            b"\x59\x48\x87\x01": [b"scene_smp_invalidate"],
        },
        "parallel.c": {
            b"\xf0\x0f\xb1\x39": [b"scene_parallel_dispatch"],  # LOCK CMPXCHG
            b"\x59\x87\x01\x89\xc0": [b"scene_parallel_collect"],
        },
        "exceptions.c": {
            b"\x0f\x20\xd0": [b"scene_arch_exception_dispatch"] * 2,
            # Only the focused breakpoint test assigns a gate to IST4.
            bytes.fromhex("48 b8 04 00 00 00 00 00 00 00 48 0f b6 c0 59 88 01"):
                [b"scene_arch_exceptions_init"] if key == TEST_OBJECTS["exception"]["exceptions.c"][0] else [],
        },
        "interrupts.c": {
            b"\xfb\x31\xc0\xc9\xc3": [b"scene_arch_interrupts_enable"],
            b"\xfa\x31\xc0\xc9\xc3": [b"scene_arch_interrupts_disable"],
            b"\x9c\x58\xfa\x59\x48\x89\x01": [b"scene_arch_interrupts_save"],
            b"\x9c\x58\x59\x48\x89\x01": [b"scene_arch_interrupts_enabled"],
        },
        "apic.c": {
            b"\x59\x0f\x32\x41\x58\x41\x89\x10": [b"read_msr"],
            b"\x5a\x58\x59\x0f\x30": [b"write_msr"],
            b"\x8b\x44\x24\x18\x8b\x00\x31\xc9\x0f\xa2": [b"processor_has_apic"],
            b"\x59\x58\x0f\xa2": [b"read_cpuid"],
        },
        "context.c": {
            b"\x0f\x20\xc0": [b"scene_arch_context_init"] * 2,
            b"\x0f\x20\xe0": [b"scene_arch_context_init"] * 2,
            # Restore CR0, CR4, then initialize and load the FXSAVE64 image.
            bytes.fromhex("59 5a 0f 22 c2 0f 22 e1 db e3 48 0f ae 08"): [b"scene_arch_context_init"],
        },
        "thread.c": {
            b"\x0f\xbc\xc0": [b"accept_notifications"],
            b"\x48\xf7\xd8\xf0\x0f\xc1\x01": [b"unblock"],  # NEG and LOCK XADD
        },
    }
    if source not in checks:
        return
    functions = sorted((offset, name) for name, _, section, offset in symbols if section == 1)
    for opcode, names in checks[source].items():
        owners = []
        for index, (start, name) in enumerate(functions):
            end = functions[index + 1][0] if index + 1 < len(functions) else len(code)
            owners.extend([name] * code.count(opcode, start, end))
        if sorted(owners) != sorted(names):
            raise ValueError(f"unexpected {opcode.hex()} instructions in {key}")


# The bootloader walks all three aligned sections, including objects
# that have no C references. Pin their exact ABI and compare payloads
# with a separate Clang compile of the unmodified protocol adapter.
REQUESTS = ((".limine_requests_start", 32), (".limine_requests", 432), (".limine_requests_end", 16))
REQUEST_OBJECTS = {
    b"requests_start": (10, 0, 32), b"base_revision": (11, 0, 24),
    b"bootloader_request": (11, 24, 48), b"command_request": (11, 72, 48),
    b"framebuffer_request": (11, 120, 48), b"memory_map_request": (11, 168, 48),
    b"hhdm_request": (11, 216, 48), b"rsdp_request": (11, 264, 48),
    b"module_request": (11, 312, 64), b"mp_request": (11, 376, 56), b"requests_end": (12, 0, 16),
}


def check_requests(raw: bytes, symbols: list) -> None:
    symtab = struct.unpack_from("<Q", raw, 64 + 5 * 64 + 24)[0]
    found = {name: (section, offset, struct.unpack_from("<Q", raw, symtab + 24 * i + 16)[0])
             for i, (name, info, section, offset) in enumerate(symbols) if info == 1 and section >= 10}
    if found != REQUEST_OBJECTS:
        raise ValueError("unexpected Limine request objects")


def reference_tables(build: Path, clang: str, *, lapic: bool = False) -> dict[str, bytes]:
    """Collect protocol requests and reassemble read-only pools from Clang tables."""
    layouts = {
        "limine_boot.c": REQUESTS,
        "fat_name.c": (("folding", 3360), ("offsets", 13)),
        "usb_hid.c": (("key.codes", 408), ("hid_keyboard_decode.modifiers", 32)),
        "keymap.c": (("us_symbols", 848), ("de_symbols", 848), ("de_altgr", 424),
                     ("ar_symbols", 848), ("intl_altgr", 848), ("scene_key_action.navigation", 44),
                     ("latin", 432)),
        "virgl.c": (("vertex", 59), ("fragment", 297), ("quad_vertex", 110), ("quad_fragment", 208),
                    ("virgl_project.indices", 24)),
    }
    result = {}
    with tempfile.TemporaryDirectory(dir=build) as temp:
        target = Path(temp) / "tables.o"
        for unit, layout in layouts.items():
            # Optimization may fold or eliminate local arrays. Clang's object
            # order and alignment also differ from the guest compiler's.
            subprocess.run([clang, "--target=x86_64-unknown-none-elf", "-ffreestanding", "-std=c17",
                            "-Ikernel/include", "-Iinclude", "-Ithird_party/text", "-Ithird_party/limine", "-O0", "-fdata-sections",
                            "-c", KERNEL_C[unit][2], "-o", str(target.resolve())],
                           cwd=ROOT.parent, check=True, timeout=30)
            raw = target.read_bytes()
            header = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
            sections = [struct.unpack_from("<II4QIIQQ", raw, header[6] + 64 * i) for i in range(header[12])]
            start, length = sections[header[13]][4:6]
            strings = raw[start:start + length]
            tables = {}
            for off, kind, flags, _, pos, size, _, _, align, _ in sections:
                name = strings[off:].split(b"\0", 1)[0]
                if unit == "limine_boot.c" and name.startswith(b".limine_requests"):
                    if (kind, flags, align) != (1, 3, 16) or name in tables:
                        raise ValueError("unexpected Clang Limine section")
                    tables[name] = raw[pos:pos + size]
                elif name.startswith(b".rodata.") and kind == 1 and flags == 2:
                    tables[name[8:]] = raw[pos:pos + size]
            if any(len(tables.get(name.encode(), b"")) != size for name, size in layout):
                raise ValueError(f"missing or malformed Clang constants in {unit}")
            if unit == "limine_boot.c":
                result.update({name: tables[name.encode()] for name, _ in layout})
                continue
            pool = bytearray()
            for name, _ in layout:
                if name == "offsets":
                    # The decoder compares the UTF-8 encoding of U+FFFD between the two tables.
                    pool.extend(b"\xef\xbf\xbd\0")
                if name == "virgl_project.indices":
                    # The four byte strings are followed by six uint32_t indices.
                    pool.extend(bytes(-len(pool) % 4))
                pool.extend(tables[name.encode()])
            result[unit] = bytes(pool)
        # Compare the guest's strings in source order and its calls, including
        # code after a _Noreturn call that Clang can remove even at -O0.
        for test in ("", *ENTRY_TESTS):
            key, *flags = entry_object(test, lapic)
            output = subprocess.check_output(
                [clang, "--target=x86_64-unknown-none-elf", "-ffreestanding", "-std=c17",
                 "-Ikernel/include", "-Iinclude", *(f"-D{name}=1" for name in flags),
                 "-E", "-P", KERNEL_C["main.c"][2]], cwd=ROOT.parent, timeout=30)
            result[key] = output[output.index(b"static uint32_t timer_callback_results"):]
    return result


def kernel_c_objects(files: dict[str, bytes], pools: dict[str, bytes], *,
                     test: str = "", lapic: bool = False) -> dict[str, bytes]:
    """Check actual exports and dependencies before using the new C units in the kernel."""
    methods = (b"start", b"stop", b"link", b"receive", b"transmit", b"interrupts")
    drivers = {"virtio_net.c": (b"virtio_net", 56), "e1000.c": (b"e1000", 24)}
    paging_exports = {
        b"scene_paging_init", b"scene_paging_take_ownership", b"scene_paging_map", b"scene_paging_map_new",
        b"scene_paging_unmap", b"scene_paging_translate", b"scene_paging_query_flags", b"scene_paging_root",
        b"scene_paging_is_owned", b"scene_paging_owned_table_count", b"scene_space_create", b"scene_space_destroy",
        b"scene_space_current", b"scene_space_map", b"scene_space_unmap", b"scene_space_seal", b"scene_space_query",
        b"scene_space_read", b"scene_space_write", b"scene_space_pin", b"scene_space_unpin", b"scene_space_switch",
    }
    paging_data = {b"next_space_id": 0}
    paging_image = struct.pack("<Q", 1)
    variants = test_objects(lapic)[test] if test else {}
    entry_key = variants.get("main.c", (KERNEL_C["main.c"][1],))[0]
    entry = pools[entry_key]
    if "paging.c" in variants:
        paging_exports.add(b"scene_test_space_allocation_limit")
        paging_data[b"allocation_limit"] = 8
        paging_image += b"\xff" * 8
        if test == "address-space":
            paging_exports.add(b"scene_test_kernel_branch")
    fat_names = {b"fat_parse_name", b"fat_make_alias", b"fat_alias_number", b"fat_match", b"fat_short_text",
                 b"fat_display", b"fat_put_part", b"fat_get_part", b"fat_finish_parts"}
    transactions = {b"fat_recover", b"fat_begin", b"fat_end", b"fat_room", b"fat_read", b"fat_write"}
    fat = {b"scene_fat_mount", b"scene_fat_lookup", b"scene_fat_mkdir", b"scene_fat_remove", b"scene_fat_rename",
           b"scene_fat_fstat", b"scene_fat_open", b"scene_fat_size", b"scene_fat_read", b"scene_fat_write",
           b"scene_fat_list"}
    virgl = {b"virgl_pipeline", b"virgl_depth_setup", b"virgl_project", b"virgl_draw"}
    gpu = {b"scene_virtio_gpu_start", b"scene_virtio_gpu_spatial", b"scene_virtio_gpu_present", b"scene_virtio_gpu_stop"}
    hid = {b"hid_pointer_parse", b"hid_pointer_decode", b"hid_keyboard_decode", b"hid_keyboard_tick", b"hid_leds"}
    xhci = {b"xhci_start", b"xhci_stop", b"xhci_connected", b"xhci_address", b"xhci_disable", b"xhci_packet",
            b"xhci_configure", b"xhci_control", b"xhci_interrupt_in", b"xhci_poll"}
    message_io = {b"scene_space_current", b"scene_space_read", b"scene_space_write", b"scene_process_current",
                  b"scene_thread_wait_until", b"scene_wait_queue_wake_one", b"scene_wait_queue_wake_all",
                  b"scene_process_mailbox", b"scene_condition_lock", b"scene_condition_unlock"}
    expected = {
        "limine_boot.c": ({b"scene_boot_protocol_supported", b"scene_boot_collect", b"scene_boot_start_cpu"},
                          {b"scene_arch_secondary_entry", b"memcmp"},
                          {b"secondary", b"requested", b"remember_range"}),
        "main.c": ({b"kmain"}, set(re.findall(rb"\b(scene_\w+)\s*\(", entry)),
                   {b"record_timer_callback", b"record_irq_probe", b"start_input"}),
        "ipc.c": (
            {b"scene_mailbox_init", b"scene_mailbox_forget", b"scene_ipc_permitted", b"scene_ipc_notify_exit",
             b"scene_ipc_send", b"scene_ipc_receive", b"scene_ipc_allow"},
            message_io | {b"scene_request_recheck"},
            {b"readable", b"allowed", b"grant", b"enqueue", b"wait_error"}),
        "request.c": (
            {b"scene_service_publish", b"scene_service_desktop", b"scene_service_lookup",
             b"scene_request_call", b"scene_request_recheck"},
            message_io | {b"scene_ipc_permitted", b"scene_thread_can_wait", b"scene_thread_bootstrap",
                          b"scene_clock_monotonic_ns", b"memcpy", b"memset"},
            {b"permitted", b"wait_error", b"finish", b"active", b"cycle", b"completed", b"request",
             b"select_request", b"lookup", b"accept_request", b"reply"}),
        "process.c": (
            {b"scene_process_spawn", b"scene_process_spawn_args", b"scene_process_spawn_streams",
             b"scene_process_current", b"scene_process_parent", b"scene_process_count", b"scene_process_try_wait",
             b"scene_process_wait", b"scene_process_reap_orphans", b"scene_process_exit", b"scene_process_files",
             b"scene_process_fault", b"scene_process_wait_user", b"scene_process_memory", b"scene_process_link",
             b"scene_process_authorized", b"scene_process_mailbox"},
            {b"scene_arch_enter_user", b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
             b"scene_space_create", b"scene_space_destroy", b"scene_space_current", b"scene_space_map",
             b"scene_space_query", b"scene_space_read", b"scene_space_write", b"scene_audio_release",
             b"scene_cpu_current", b"scene_arch_interrupts_disable", b"scene_panic", b"scene_slab_allocate",
             b"scene_slab_free", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_preemption_get_info", b"scene_thread_current", b"scene_thread_wait",
             b"scene_wait_queue_wake_all", b"scene_files_init", b"scene_files_redirect", b"scene_files_release",
             b"scene_mailbox_init", b"scene_mailbox_forget", b"scene_ipc_notify_exit", b"scene_thread_create_process",
             b"scene_thread_reap_process", b"scene_condition_lock", b"scene_condition_unlock",
             b"scene_thread_user_return", b"scene_thread_exit_locked", b"scene_region_map",
             b"scene_region_unmap", b"scene_region_seal"},
            {b"start", b"current", b"prepare_stack", b"arguments", b"release", b"finish", b"child_link", b"reap",
             b"child_done"}),
        "syscall.c": (
            {b"scene_syscall_local", b"scene_syscall"},
            {b"scene_space_current", b"scene_space_write", b"scene_process_current", b"scene_process_parent",
             b"scene_process_exit", b"scene_audio_call", b"scene_nic_call", b"scene_entropy_read", b"scene_pci_at",
             b"scene_clock_monotonic_ns", b"scene_display_compose", b"scene_display_call", b"scene_program_spawn_user",
             b"scene_thread_yield", b"scene_thread_sleep_until", b"scene_vfs_local", b"scene_vfs_call",
             b"scene_process_wait_user", b"scene_process_memory", b"scene_process_link", b"scene_service_lookup",
             b"scene_request_call", b"scene_thread_user_set_affinity", b"scene_ipc_send", b"scene_ipc_receive",
             b"scene_ipc_allow"}, set()),
        "program.c": (
            {b"scene_program_boot", b"scene_program_collect", b"scene_program_spawn_user"},
            {b"scene_space_current", b"scene_space_read", b"scene_process_spawn_streams", b"scene_process_current",
             b"scene_process_try_wait", b"scene_audio_start", b"scene_audio_collect", b"scene_console_start",
             b"scene_initramfs_mount", b"scene_initramfs_open", b"scene_elf_interpreted", b"scene_elf_load",
             b"scene_heap_allocate", b"scene_heap_free", b"scene_display_lost", b"scene_display_grant",
             b"scene_log_line", b"scene_log_hex", b"scene_log_u64", b"scene_panic", b"scene_nic_start",
             b"scene_nic_publish", b"scene_nic_stop", b"scene_entropy_start", b"scene_thread_preempt_disable",
             b"scene_thread_preempt_enable", b"scene_thread_preemption_start", b"scene_thread_preemption_stop",
             b"scene_vfs_init", b"scene_vfs_start", b"scene_vfs_abort_start", b"scene_vfs_recover_console",
             b"scene_vfs_executable", b"scene_files_valid_streams", b"scene_process_files", b"scene_usb_start",
             b"scene_usb_collect", b"scene_service_publish", b"scene_service_desktop", b"scene_service_lookup"},
            {b"launch"}),
        "fat_name.c": (
            fat_names, {b"memcmp", b"memmove", b"memset", b"scene_text_input_encode_utf8", b"scene_utf8_feed"},
            {b"scalar", b"fold", b"allowed", b"valid_end", b"short_char", b"plain_key", b"checksum"}),
        "fat_transaction.c": (
            transactions,
            {b"scene_block_read", b"scene_block_write", b"scene_block_flush", b"scene_heap_allocate",
             b"scene_heap_free", b"scene_log_u64", b"scene_panic", b"memcmp", b"memcpy"},
            {b"flush", b"crc32", b"read_raw", b"write_raw", b"publish", b"clean", b"valid_target",
             b"restore", b"replay", b"prepare", b"commit"}),
        "fat32.c": (
            fat,
            fat_names | transactions | {b"scene_block_read", b"scene_heap_allocate", b"scene_heap_free",
                                        b"scene_log_u64", b"scene_panic", b"memcpy", b"memset"},
            {b"sector", b"get16", b"get32", b"put16", b"put32", b"resume_release", b"valid", b"walk_link",
             b"link_value", b"set_link", b"allocate", b"first", b"set_first", b"same_name", b"initialize_entry",
             b"dots_match", b"describe", b"reserve_alias", b"scan", b"find", b"ensure_slot", b"publish_entry",
             b"retire", b"create_entry", b"cluster_count", b"chain", b"release_batch", b"detach", b"empty_size",
             b"transfer"}),
        "vfs.c": (
            {b"scene_vfs_init", b"scene_vfs_start", b"scene_vfs_abort_start", b"scene_vfs_recover_console",
             b"scene_vfs_executable", b"scene_files_init", b"scene_files_redirect", b"scene_files_valid_streams",
             b"scene_files_release", b"scene_vfs_local", b"scene_vfs_call"},
            fat | {b"scene_block_start", b"scene_block_stop", b"scene_ahci_probe", b"scene_ahci_close",
                   b"scene_ata_probe", b"scene_console_start", b"scene_console_read", b"scene_cpu_current",
                   b"scene_heap_allocate", b"scene_heap_free", b"scene_log_line", b"scene_panic", b"memcpy",
                   b"memset", b"scene_serial_write_char", b"scene_slab_allocate", b"scene_slab_free",
                   b"scene_space_current", b"scene_space_read", b"scene_space_write", b"scene_thread_preempt_disable",
                   b"scene_thread_preempt_enable", b"scene_thread_wait", b"scene_wait_queue_wake_one",
                   b"scene_wait_queue_wake_all", b"scene_initramfs_lookup", b"scene_initramfs_child",
                   b"scene_initramfs_open", b"scene_process_files", b"scene_virtio_block_probe",
                   b"scene_virtio_block_close", b"scene_condition_lock", b"scene_condition_unlock",
                   b"scene_thread_can_wait", b"scene_thread_bootstrap"},
            {b"length", b"owns_volume", b"enter_volume", b"leave_volume", b"copy_name", b"same", b"mount_point",
             b"identify", b"resolve", b"user_path", b"retain", b"drop", b"make_pipe", b"reserve_pipe", b"pipe_poll",
             b"pipe_transfer", b"conflicting_open_locked", b"conflicting_open", b"invalidate_directory",
             b"changed_since", b"directory_revision", b"open_file", b"seek", b"transfer", b"list", b"directory_index",
             b"contains_cluster", b"referenced_locked", b"referenced", b"rename_to", b"publish", b"path_operation",
             b"dispatch", b"reserve_offset", b"archive_io", b"local_stream"}),
        "virgl.c": (virgl, {b"memcpy", b"memset"}, {b"half_extent", b"coordinate"}),
        "virtio_gpu.c": (
            gpu,
            virgl | {b"scene_arch_cpu_relax", b"scene_arch_interrupts_enabled", b"scene_pci_count", b"scene_pci_at",
                     b"scene_cpu_current", b"scene_thread_sleep_until", b"scene_thread_wait_until", b"virtio_begin",
                     b"virtio_restart", b"virtio_queue_init", b"virtio_start", b"virtio_submit", b"virtio_take",
                     b"virtio_ready", b"virtio_healthy", b"virtio_generation", b"virtio_stop", b"scene_thread_can_wait",
                     b"scene_thread_bootstrap", b"scene_clock_monotonic_ns", b"scene_heap_allocated_bytes",
                     b"scene_log_line", b"scene_log_u64", b"memcpy", b"memset", b"scene_paging_owned_table_count",
                     b"scene_physical_free_pages"},
            {b"command", b"render", b"ready", b"submit", b"virgl_context", b"display_info", b"resource",
             b"setup_renderer", b"texture_transfer", b"edge", b"sample", b"matches", b"scale", b"depth_test",
             b"draw", b"update", b"setup_scanout", b"configure"}),
        "display.c": (
            {b"scene_display_init", b"scene_display_start_gpu", b"scene_display_lost", b"scene_display_grant",
             b"scene_display_compose", b"scene_display_call"},
            gpu | {b"scene_cpu_count", b"scene_space_current", b"scene_space_read", b"scene_space_write",
                   b"scene_process_current", b"scene_process_parent", b"scene_input_wait_until", b"scene_input_dropped",
                   b"scene_log_line", b"scene_log_u64", b"scene_key_action", b"scene_text_input_translate",
                   b"scene_thread_parallel_for"},
            {b"input", b"present_rows", b"copy_pixels", b"present", b"valid_plane", b"key_value", b"coordinate"}),
        "usb_hid.c": (
            hid, {b"scene_input_push_key", b"key_transition"},
            {b"key", b"sign_extend", b"fields", b"extract", b"normalized", b"repeatable", b"transition"}),
        "usb.c": (
            {b"scene_usb_start", b"scene_usb_collect", b"usb_report"},
            hid | xhci | {b"scene_clock_monotonic_ns", b"scene_log_line", b"scene_log_u64", b"memset",
                          b"scene_input_push_pointer", b"scene_pci_find", b"scene_thread_create_with_priority",
                          b"scene_thread_reap", b"scene_thread_bootstrap"},
            {b"word", b"describe", b"descriptors", b"detach", b"scan", b"service"}),
        "xhci.c": (
            xhci,
            {b"scene_arch_cpu_relax", b"scene_pci_claim", b"scene_pci_region", b"scene_pci_release",
             b"scene_pci_msix_attach", b"scene_pci_msix_detach", b"scene_pci_dma_allocate", b"scene_pci_master",
             b"scene_pci_dma_free", b"scene_thread_sleep_until", b"scene_thread_wait_until", b"scene_wait_queue_wake_one",
             b"usb_report", b"scene_clock_monotonic_ns", b"scene_log_line", b"scene_log_hex", b"scene_log_u64",
             b"memcpy", b"memset", b"scene_thread_can_wait"},
            {b"base", b"bus", b"command", b"page", b"ring", b"write64", b"delay", b"wait_bits", b"reset", b"protocols",
             b"interrupt", b"allocate", b"enqueue", b"ready", b"take", b"dispatch", b"completion", b"port_status",
             b"input_context", b"set_pipe"}),
        "keymap.c": ({b"scene_key_action", b"scene_key_symbol", b"scene_compose_key", b"scene_latin_parts"},
                     set(), {b"is_accent"}),
        "hda.c": (
            {b"hda_open", b"hda_close", b"hda_start", b"hda_stop", b"hda_position"},
            {b"scene_arch_cpu_relax", b"scene_pci_find", b"scene_pci_claim", b"scene_pci_region",
             b"scene_pci_release", b"scene_pci_msi_attach", b"scene_pci_msi_detach", b"scene_pci_dma_allocate",
             b"scene_pci_master", b"scene_pci_dma_free", b"scene_wait_queue_wake_one", b"scene_clock_monotonic_ns",
             b"scene_log_hex", b"scene_log_u64"},
            {b"interrupt", b"wait_bits", b"delay", b"reset", b"verb", b"param", b"children", b"unmute",
             b"route", b"discover"}),
        "audio.c": (
            {b"scene_audio_start", b"scene_audio_collect", b"scene_audio_release", b"scene_audio_call"},
            {b"scene_space_current", b"scene_space_read", b"scene_process_current", b"scene_arch_interrupts_save",
             b"scene_arch_interrupts_restore", b"scene_clock_monotonic_ns", b"scene_cpu_current",
             b"scene_heap_allocate", b"scene_heap_free", b"scene_log_line", b"scene_panic", b"memcpy", b"memset",
             b"scene_thread_create_with_priority", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_reap", b"scene_thread_wait", b"scene_thread_wait_until", b"scene_wait_queue_wake_one",
             b"scene_wait_queue_wake_all", b"scene_thread_can_wait", b"scene_thread_bootstrap",
             b"hda_open", b"hda_close", b"hda_start", b"hda_stop", b"hda_position"},
            {b"changed", b"find", b"queued", b"clamp", b"mix", b"pump", b"serve", b"ready", b"submit"}),
        "memory.c": ({b"memcmp", b"memmove"}, {b"memcpy"}, set()),
        "ranges.c": ({b"scene_boot_firmware_span", b"scene_boot_device_span"}, set(), set()),
        "utf8.c": ({b"scene_text_input_encode_utf8", b"scene_utf8_feed", b"scene_utf8_finish"}, set(), set()),
        "framebuffer.c": ({b"scene_framebuffer_draw_boot_scene"}, set(),
                          {b"pack_rgb", b"fill_rectangle", b"scale_component"}),
        "acpi.c": ({b"scene_acpi_find_table"}, {b"scene_boot_firmware_span"},
                   {b"bytes_equal", b"checksum_valid", b"table_at", b"read_unaligned_entry"}),
        "hpet.c": ({b"scene_arch_hpet_init", b"scene_arch_hpet_ready", b"scene_arch_hpet_counter",
                    b"scene_arch_hpet_frequency_hz"},
                   {b"scene_acpi_find_table", b"scene_boot_device_span", b"scene_arch_apic_reserved",
                    b"scene_paging_map", b"scene_paging_unmap"},
                   {b"read_register", b"write_register"}),
        "madt.c": ({b"madt_find_cpu", b"madt_parse", b"madt_check_pins", b"madt_locate", b"madt_route_irq"},
                   {b"memcpy", b"memcmp"}, {b"read32", b"cpu", b"io", b"override"}),
        "irq.c": ({b"scene_irq_attach", b"scene_irq_detach", b"scene_irq_dispatch", b"scene_irq_registered_count"},
                  {b"scene_arch_irq_enable", b"scene_arch_irq_disable", b"scene_arch_interrupts_save",
                   b"scene_arch_interrupts_restore"}, {b"attach_locked", b"detach_locked"}),
        "key_state.c": ({b"key_modifiers", b"key_transition"}, set(), set()),
        "ps2_keyboard.c": (
            {b"scene_ps2_keyboard_init", b"scene_ps2_keyboard_service", b"scene_ps2_keyboard_leds",
             b"scene_ps2_keyboard_scancodes"},
            {b"scene_input_push_key", b"scene_ps2_decode_key", b"scene_ps2_led_step", b"scene_ps2_led_reply",
             b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_irq_attach", b"scene_ps2_device_command", b"scene_ps2_status", b"scene_ps2_try_write_keyboard",
             b"scene_ps2_read_data", b"scene_timer_ticks"},
            {b"handle_scancode", b"keyboard_irq"}),
        "ps2_keyboard_protocol.c": (
            {b"scene_ps2_decode_key", b"scene_ps2_led_step", b"scene_ps2_led_reply"},
            {b"key_modifiers", b"key_transition"}, {b"decode_standard", b"decode_extended"}),
        "ps2_controller.c": (
            {b"scene_ps2_controller_init", b"scene_ps2_device_command", b"scene_ps2_device_read", b"scene_ps2_status",
             b"scene_ps2_try_write_keyboard", b"scene_ps2_read_data"}, {b"scene_arch_interrupts_enabled"},
            {b"read_port8", b"write_port8", b"wait_input_ready", b"wait_output_ready",
             b"write_controller_command", b"write_data", b"flush_output"}),
        "ps2_mouse.c": (
            {b"scene_ps2_mouse_init", b"scene_ps2_mouse_has_wheel", b"scene_ps2_mouse_has_extra_buttons",
             b"scene_ps2_mouse_packets"},
            {b"scene_arch_interrupts_enabled", b"scene_input_push_pointer", b"scene_irq_attach", b"scene_irq_detach",
             b"scene_ps2_device_command", b"scene_ps2_device_read", b"scene_ps2_status", b"scene_ps2_read_data",
             b"scene_ps2_mouse_negotiate", b"scene_ps2_mouse_decoder_init", b"scene_ps2_mouse_decode"},
            {b"mouse_command", b"mouse_read", b"mouse_irq"}),
        "ps2_mouse_protocol.c": (
            {b"scene_ps2_mouse_negotiate", b"scene_ps2_mouse_decoder_init", b"scene_ps2_mouse_decode"},
            set(), {b"identify", b"select_mode", b"valid_id", b"signed_field"}),
        "timer.c": ({b"scene_timer_init", b"scene_timer_frequency", b"scene_timer_ticks", b"scene_timer_wait_ticks"},
                    {b"scene_arch_timestamp_counter", b"scene_irq_attach"}, {b"write_port8", b"handle_timer_irq"}),
        "serial.c": ({b"scene_serial_init", b"scene_serial_receive", b"scene_serial_write_char", b"scene_serial_write"},
                     {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_irq_attach"},
                     {b"out8", b"in8", b"line_status", b"serial_irq"}),
        "log.c": (
            {b"scene_log_init", b"scene_log_write", b"scene_log_line", b"scene_log_hex", b"scene_log_u64",
             b"scene_panic"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_enabled", b"scene_arch_halt_forever",
             b"scene_serial_init", b"scene_serial_write_char", b"scene_serial_write", b"scene_thread_preempt_disable",
             b"scene_thread_preempt_enable", b"scene_thread_current"}, {b"begin_record", b"end_record", b"write_digits"}),
        "console.c": (
            {b"scene_console_start", b"scene_console_read"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_serial_receive",
             b"scene_serial_write_char", b"scene_serial_write", b"scene_space_current", b"scene_space_write",
             b"scene_thread_wait", b"scene_wait_queue_wake_one", b"scene_utf8_feed"},
            {b"receive", b"claim", b"take_byte", b"erase", b"edit"}),
        "tsc.c": (
            {b"scene_arch_local_timer_always_running", b"scene_arch_timestamp_counter",
             b"scene_arch_timestamp_counter_invariant", b"scene_arch_timestamp_counter_frequency_hz"},
            set(), {b"read_cpuid", b"x86_physical_bits", b"scene_x86_tsc_frequency_from_cpuid"}),
        "clock.c": (
            {b"scene_clock_get_cpu_sync", b"scene_clock_init", b"scene_clock_ready", b"scene_clock_source_name",
             b"scene_clock_source_stable", b"scene_clock_source_frequency_hz", b"scene_clock_monotonic_ns",
             b"scene_clock_get_diagnostics", b"scene_clock_tsc_check_name", b"scene_clock_join_cpus"},
            {b"scene_arch_cpu_relax", b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
             b"scene_arch_hpet_init", b"scene_arch_hpet_counter", b"scene_arch_hpet_frequency_hz",
             b"scene_arch_timestamp_counter", b"scene_arch_timestamp_counter_invariant",
             b"scene_arch_timestamp_counter_frequency_hz", b"scene_cpu_count", b"scene_cpu_current",
             b"scene_cpu_run_all", b"scene_panic", b"scene_timer_frequency", b"scene_timer_ticks",
             b"scene_timer_wait_ticks"},
            {b"scene_clock_to_ns", b"scene_clock_sample", b"scene_clock_elapsed", b"scene_clock_publish",
             b"scene_clock_evaluate_tsc", b"sample_counters", b"calibrate_tsc"}),
        "local_timer.c": (
            {b"scene_local_timer_init", b"scene_local_timer_ready", b"scene_local_timer_start_one_shot",
             b"scene_local_timer_start_periodic", b"scene_local_timer_stop", b"scene_local_timer_get_info",
             b"scene_local_timer_on_interrupt", b"scene_local_timer_after_eoi", b"scene_local_timer_accept_pit",
             b"scene_local_timer_claim", b"scene_local_timer_owned", b"scene_local_timer_begin_idle",
             b"scene_local_timer_end_idle"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_arch_local_timer_available", b"scene_arch_local_timer_always_running",
             b"scene_arch_local_timer_pending", b"scene_arch_local_timer_configure",
             b"scene_arch_local_timer_current_count", b"scene_arch_local_timer_stop", b"scene_arch_hpet_ready",
             b"scene_arch_hpet_counter", b"scene_arch_hpet_frequency_hz", b"scene_clock_ready",
             b"scene_clock_monotonic_ns", b"scene_cpu_current", b"scene_timer_frequency", b"scene_timer_ticks",
             b"scene_timer_wait_ticks"},
            {b"scene_local_timer_measure_frequency", b"scene_local_timer_one_shot_count",
             b"scene_local_timer_periodic_count", b"reference_counter", b"arm_timer", b"release_timer",
             b"start_periodic", b"resume_periodic"}),
        "timer_queue.c": (
            {b"scene_timer_queue_init", b"scene_timer_schedule_at", b"scene_timer_schedule_after",
             b"scene_timer_cancel", b"scene_timer_due", b"scene_timer_next_deadline",
             b"scene_timer_run_due_limit", b"scene_timer_run_due", b"scene_timer_pending", b"scene_timer_capacity"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_clock_ready", b"scene_clock_monotonic_ns", b"scene_heap_allocate", b"scene_heap_free",
             b"scene_panic"},
            {b"segment_for", b"order_at", b"take_slot", b"release_block", b"trim_segments", b"earlier",
             b"place", b"swap_positions", b"sift_up", b"sift_down", b"remove_slot", b"root_due"}),
        "guard.c": (
            {b"scene_memory_guard_enter", b"scene_memory_guard_leave"},
            {b"scene_arch_cpu_relax", b"scene_arch_poll_invalidation", b"scene_arch_interrupts_enabled",
             b"scene_cpu_count", b"scene_cpu_current", b"scene_panic", b"scene_thread_preempt_disable",
             b"scene_thread_preempt_enable", b"scene_thread_preempt_depth", b"scene_thread_current"},
            set()),
        "slab.c": (
            {b"scene_slab_stats", b"scene_slab_allocate", b"scene_slab_free"},
            {b"scene_panic", b"scene_memory_guard_enter", b"scene_memory_guard_leave",
             b"scene_slab_page_acquire", b"scene_slab_page_release"},
            {b"layout_for", b"move_page", b"allocate", b"find_page", b"release"}),
        "heap.c": (
            {b"scene_heap_init", b"scene_heap_allocate", b"scene_heap_free", b"scene_heap_committed_pages",
             b"scene_heap_allocated_bytes"},
            {b"scene_panic", b"scene_paging_map_new", b"scene_paging_unmap", b"scene_physical_free",
             b"scene_memory_guard_enter", b"scene_memory_guard_leave"},
            {b"block_end", b"release_pages", b"grow_to", b"page_end", b"tail_start", b"trim_tail", b"layout",
             b"split_block", b"merge_next", b"allocate_block", b"free_block"}),
        "input.c": (
            {b"scene_input_backlog", b"scene_input_init", b"scene_input_reserve", b"scene_input_trim",
             b"scene_input_maintain", b"scene_input_capacity", b"scene_input_push_key", b"scene_input_push_pointer",
             b"scene_input_pop", b"scene_input_wait", b"scene_input_wait_until", b"scene_input_pending",
             b"scene_input_dropped", b"scene_input_subscribe", b"scene_input_unsubscribe", b"scene_input_read",
             b"scene_input_read_until"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_heap_allocate", b"scene_heap_free", b"scene_panic", b"scene_thread_wait_until",
             b"scene_wait_queue_wake_one", b"scene_wait_queue_wake_all", b"scene_timer_ticks"},
            {b"find_subscriber", b"take", b"readable", b"distribute", b"link_slots", b"release_blocks",
             b"push_event", b"input_available"}),
        "initramfs.c": (
            {b"scene_initramfs_mount", b"scene_initramfs_lookup", b"scene_initramfs_child", b"scene_initramfs_open"},
            set(), {b"equal", b"hex", b"valid_name", b"component_length", b"child", b"index_path", b"index_files"}),
        "text_input.c": ({b"scene_text_input_translate"}, {b"scene_key_symbol"}, set()),
        "elf.c": (
            {b"scene_elf_interpreted", b"scene_elf_load"},
            {b"scene_space_map", b"scene_space_write", b"memcmp"},
            {b"tls_begin", b"valid_tls", b"header_valid", b"validate", b"install_tls"}),
        "regions.c": (
            {b"scene_region_map", b"scene_region_unmap", b"scene_region_seal"},
            {b"scene_space_map", b"scene_space_unmap", b"scene_space_seal", b"scene_space_query",
             b"scene_memory_guard_enter", b"scene_memory_guard_leave", b"scene_panic", b"scene_physical_free_pages"},
            {b"slot_base", b"release_pages", b"mapped"}),
        "physical.c": (
            {b"scene_physical_init", b"scene_physical_reserve", b"scene_physical_allocate_contiguous",
             b"scene_physical_free_contiguous", b"scene_physical_allocate", b"scene_physical_free",
             b"scene_physical_free_pages", b"scene_physical_metadata_pages", b"scene_physical_reserved_pages",
             b"scene_slab_page_acquire", b"scene_slab_page_release"},
            {b"scene_memory_guard_enter", b"scene_memory_guard_leave"},
            {b"intersects", b"reserve_early", b"state_at", b"set_state", b"visit_reservation", b"bitmap_frames",
             b"place_bitmap", b"extent_state", b"find_run", b"allocate_run", b"free_run"}),
        "paging.c": (
            paging_exports,
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_cpu_current", b"scene_heap_allocate", b"scene_heap_free", b"scene_panic", b"scene_physical_allocate",
             b"scene_physical_free", b"scene_memory_guard_enter", b"scene_memory_guard_leave", b"scene_smp_invalidate"},
            {b"read_cpuid", b"x86_physical_bits", b"active_root", b"is_canonical", b"physical_table", b"zero_table",
             b"release_frame", b"allocate_zeroed", b"index_at", b"find_clone", b"clone_table", b"mirror_kernel_link",
             b"map_page", b"map_new_page", b"empty_table", b"unmap_page", b"translate_page", b"find_space",
             b"free_private_tables", b"copy_range"}),
        "exceptions.c": (
            {b"scene_arch_exceptions_init", b"scene_arch_idt_load", b"scene_arch_idt_set_gate",
             b"scene_arch_exception_dispatch"},
            {b"scene_arch_halt_forever", b"scene_arch_ist_index", b"scene_arch_kernel_stack_top",
             b"scene_log_line", b"scene_log_hex", b"scene_log_u64", b"scene_process_fault",
             b"scene_thread_user_affinity", b"scene_thread_user_service", b"scene_syscall_stub",
             b"scene_arch_load_idt"}, set()),
        "interrupts.c": (
            {b"scene_arch_message_attach", b"scene_arch_message_detach", b"scene_arch_irq_enable",
             b"scene_arch_irq_disable", b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
             b"scene_arch_interrupts_enabled", b"scene_arch_interrupts_init", b"scene_arch_interrupts_activate_apic",
             b"scene_arch_interrupt_controller", b"scene_arch_local_apic_id", b"scene_arch_timer_gsi",
             b"scene_arch_interrupts_enable", b"scene_arch_interrupts_disable", b"scene_arch_interrupt_dispatch"},
            {b"scene_arch_apic_init", b"scene_arch_apic_disable_for_pic", b"scene_arch_apic_set_irq",
             b"scene_arch_apic_eoi", b"scene_arch_apic_ready", b"scene_arch_apic_id", b"scene_arch_apic_timer_gsi",
             b"scene_local_timer_on_interrupt", b"scene_local_timer_after_eoi", b"scene_local_timer_accept_pit",
             b"scene_cpu_current", b"scene_parallel_tick", b"scene_parallel_collect", b"scene_parallel_watchdog",
             b"scene_thread_on_wait_ipi", b"scene_thread_on_wait_tick", b"scene_thread_on_timer_return",
             b"scene_thread_user_cpus", b"scene_thread_user_affinity", b"scene_thread_user_service",
             b"scene_thread_user_return", b"scene_process_fault", b"scene_process_authorized", b"scene_syscall_local",
             b"scene_syscall", b"scene_arch_poll_invalidation", b"scene_arch_job_pending", b"scene_clock_monotonic_ns",
             b"scene_arch_kernel_stack_top", b"scene_panic", b"scene_arch_idt_set_gate", b"scene_irq_dispatch",
             b"scene_apic_spurious_stub", b"scene_local_timer_stub", b"scene_tlb_stub", b"scene_work_stub"},
            {b"write_port8", b"io_wait", b"write_masks", b"remap_pic", b"end_of_interrupt"}),
        "virtio_rng.c": (
            {b"scene_entropy_start", b"scene_entropy_stop", b"scene_entropy_read"},
            {b"scene_pci_count", b"scene_pci_at", b"scene_space_current", b"scene_space_write",
             b"scene_thread_preempt_disable", b"scene_thread_preempt_enable", b"scene_thread_bootstrap",
             b"virtio_begin", b"virtio_queue_init", b"virtio_start", b"virtio_submit", b"virtio_take",
             b"virtio_ready", b"virtio_healthy", b"virtio_stop", b"scene_log_line", b"memset"},
            {b"consume"}),
        "virtio_net.c": (
            set(),
            {b"virtio_begin", b"virtio_queue_init", b"virtio_start", b"virtio_submit", b"virtio_take",
             b"virtio_ready", b"virtio_healthy", b"virtio_generation", b"virtio_stop", b"scene_log_line",
             b"memcpy", b"memset"},
            set(methods)),
        "e1000.c": (
            set(),
            {b"scene_arch_cpu_relax", b"scene_pci_claim", b"scene_pci_region", b"scene_pci_release",
             b"scene_pci_dma_allocate", b"scene_pci_master", b"scene_pci_dma_free", b"scene_clock_monotonic_ns",
             b"scene_log_line", b"memcpy"},
            set(methods) | {b"reset", b"ring"}),
        "nic.c": (
            {b"scene_nic_start", b"scene_nic_publish", b"scene_nic_stop", b"scene_nic_call"},
            {b"scene_space_current", b"scene_space_read", b"scene_space_write", b"scene_process_current",
             b"scene_log_line", b"memcmp", b"scene_condition_lock", b"scene_condition_unlock",
             b"scene_thread_bootstrap", b"scene_process_mailbox", b"scene_pci_count", b"scene_pci_at"},
            {b"receive", b"transmit"}),
        "virtio_pci.c": (
            {b"virtio_begin", b"virtio_restart", b"virtio_queue_init", b"virtio_start", b"virtio_submit",
             b"virtio_take", b"virtio_ready", b"virtio_healthy", b"virtio_generation", b"virtio_stop"},
            {b"scene_arch_cpu_relax", b"scene_pci_read32", b"scene_pci_claim", b"scene_pci_bar_size",
             b"scene_pci_region", b"scene_pci_release", b"scene_pci_msix_attach", b"scene_pci_msix_detach",
             b"scene_pci_dma_allocate", b"scene_pci_master", b"scene_pci_dma_free", b"scene_wait_queue_wake_all",
             b"scene_clock_ready", b"scene_clock_monotonic_ns"},
            {b"discover", b"reset", b"interrupt", b"negotiate", b"configuration_vector", b"write_address"}),
        "virtio_block.c": (
            {b"scene_virtio_block_probe", b"scene_virtio_block_close", b"scene_virtio_block_interrupts"},
            {b"scene_arch_cpu_relax", b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
             b"scene_arch_interrupts_enabled", b"scene_arch_enable_and_wait", b"scene_pci_count", b"scene_pci_at",
             b"scene_cpu_current", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_sleep_until", b"scene_thread_wait_until", b"virtio_begin", b"virtio_queue_init",
             b"virtio_start", b"virtio_submit", b"virtio_take", b"virtio_ready", b"virtio_healthy",
             b"virtio_generation", b"virtio_stop", b"scene_thread_can_wait", b"scene_thread_bootstrap",
             b"scene_clock_monotonic_ns", b"scene_log_line", b"scene_log_u64", b"memcmp", b"memcpy",
             b"memset", b"scene_block_active"},
            {b"command", b"flush", b"capacity", b"fault", b"ready", b"read_one", b"write_one", b"bind", b"probe"}),
        "ahci.c": (
            {b"scene_ahci_probe", b"scene_ahci_close", b"scene_ahci_interrupts"},
            {b"scene_block_active", b"scene_clock_ready", b"scene_clock_monotonic_ns", b"scene_cpu_current",
             b"scene_log_line", b"scene_log_u64", b"memcpy", b"memset", b"scene_arch_cpu_relax",
             b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_pci_find", b"scene_pci_claim", b"scene_pci_bar_size", b"scene_pci_region", b"scene_pci_release",
             b"scene_pci_msi_attach", b"scene_pci_msi_detach", b"scene_pci_dma_allocate", b"scene_pci_master",
             b"scene_pci_dma_free", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_sleep_until", b"scene_thread_wait_until", b"scene_wait_queue_wake_one",
             b"scene_thread_can_wait", b"scene_thread_bootstrap"},
            {b"flush", b"command", b"wait_bits", b"adapter", b"eligible", b"stop_engines", b"reset", b"acknowledge",
             b"interrupt", b"launch", b"complete", b"issue", b"identify", b"read_one", b"write_one", b"release",
             b"bind"}),
        "arch/pci.c": (
            {b"scene_pci_ecam", b"pci_windows_init", b"pci_window_count", b"pci_window_at", b"pci_open",
             b"pci_edit", b"pci_set16", b"pci_set_bar", b"pci_mmio_span", b"pci_close", b"pci_get"},
            {b"scene_boot_device_span", b"scene_acpi_find_table", b"scene_arch_apic_reserved",
             b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_log_line", b"scene_log_u64",
             b"scene_panic", b"scene_paging_map", b"scene_paging_unmap", b"scene_paging_translate"},
            {b"read_cpuid", b"x86_physical_bits", b"platform_span", b"bus_address", b"parse_windows",
             b"in32", b"out32", b"ports_available", b"locate", b"open_view", b"selector"}),
        "drivers/pci.c": (
            {b"scene_pci_init", b"scene_pci_count", b"scene_pci_at", b"scene_pci_find", b"scene_pci_read32",
             b"pci_known", b"pci_decode_bars", b"pci_capabilities"},
            {b"scene_pci_ecam", b"pci_windows_init", b"pci_window_count", b"pci_window_at", b"pci_open",
             b"pci_close", b"pci_get", b"scene_memory_guard_enter", b"scene_memory_guard_leave", b"scene_panic",
             b"scene_physical_allocate", b"scene_physical_free"},
            {b"append", b"describe", b"scan_bus"}),
        "pci_driver.c": (
            {b"scene_pci_claim", b"scene_pci_bar_size", b"scene_pci_region", b"scene_pci_release",
             b"scene_pci_msix_attach", b"scene_pci_msix_detach", b"scene_pci_msi_attach", b"scene_pci_msi_detach",
             b"scene_pci_dma_allocate", b"scene_pci_master", b"scene_pci_dma_free"},
            {b"scene_pci_count", b"scene_pci_at", b"scene_pci_find", b"pci_known", b"pci_edit", b"pci_set16",
             b"pci_set_bar", b"pci_mmio_span", b"pci_close", b"pci_get", b"scene_memory_guard_enter",
             b"scene_memory_guard_leave", b"scene_arch_message_attach", b"scene_arch_message_detach",
             b"scene_arch_interrupts_enabled", b"scene_cpu_current", b"scene_heap_allocate", b"scene_heap_free",
             b"scene_panic", b"memset", b"scene_paging_map", b"scene_paging_unmap",
             b"scene_physical_allocate_contiguous", b"scene_physical_free_contiguous"},
            {b"msix_layout", b"available", b"discard", b"lookup", b"set_command", b"current", b"distinct",
             b"measure", b"prepare", b"unclaimed_display", b"unmap_pages", b"map_range", b"configure_message",
             b"msi_word", b"restore_msi", b"configure_msi"}),
        "ata.c": (
            {b"scene_ata_probe"},
            {b"scene_block_active", b"scene_clock_ready", b"scene_clock_monotonic_ns", b"scene_log_hex",
             b"scene_log_u64", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_sleep_until", b"scene_thread_can_wait", b"scene_thread_bootstrap"},
            {b"flush", b"in8", b"out8", b"settle", b"poll", b"read_sector", b"issue", b"read_one",
             b"write_one", b"identify"}),
        "block.c": (
            {b"scene_block_start", b"scene_block_stop", b"scene_block_active", b"scene_block_attached",
             b"scene_block_read", b"scene_block_write", b"scene_block_flush"},
            {b"scene_log_u64", b"scene_panic", b"scene_thread_create_with_priority", b"scene_thread_preempt_disable",
             b"scene_thread_preempt_enable", b"scene_thread_preemption_get_info", b"scene_thread_yield",
             b"scene_thread_reap", b"scene_thread_current", b"scene_thread_wait", b"scene_wait_queue_wake_one",
             b"scene_condition_lock", b"scene_condition_unlock", b"scene_thread_can_wait", b"scene_thread_bootstrap"},
            {b"execute", b"take", b"serve", b"completed", b"submit", b"transfer"}),
        "descriptors.c": (
            {b"scene_secondary_stack", b"scene_secondary_descriptors", b"scene_arch_descriptors_init",
             b"scene_arch_ist_index", b"scene_arch_select_kernel_stack", b"scene_arch_kernel_stack_top"},
            {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_cpu_current",
             b"scene_arch_load_gdt"},
            {b"stack_top", b"install_tss_descriptor", b"install"}),
        "apic.c": (
            {b"scene_arch_apic_init", b"scene_arch_apic_disable_for_pic", b"scene_arch_apic_set_irq",
             b"scene_arch_apic_eoi", b"scene_arch_apic_ready", b"scene_arch_apic_reserved",
             b"scene_arch_apic_uid", b"scene_arch_apic_secondary", b"scene_arch_apic_current",
             b"scene_arch_apic_send", b"scene_arch_apic_id", b"scene_arch_apic_timer_gsi",
             b"scene_arch_local_timer_available", b"scene_arch_local_timer_pending",
             b"scene_arch_local_timer_configure", b"scene_arch_local_timer_current_count",
             b"scene_arch_local_timer_stop"},
            {b"scene_boot_device_span", b"scene_acpi_find_table", b"madt_parse", b"madt_find_cpu",
             b"madt_check_pins", b"madt_route_irq", b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
             b"scene_log_u64", b"scene_panic", b"scene_paging_map", b"scene_paging_unmap"},
            {b"read_cpuid", b"x86_physical_bits", b"read_msr", b"write_msr", b"processor_has_apic",
             b"local_read", b"local_write", b"io_address", b"io_read", b"io_write", b"map_controllers",
             b"enable_local"}),
        "context.c": (
            {b"scene_arch_context_init", b"scene_arch_context_prepare", b"scene_arch_context_switch"},
            {b"scene_arch_interrupts_enabled", b"scene_arch_select_kernel_stack", b"memcpy", b"scene_arch_swap_stacks"},
            {b"read_cpuid", b"x86_physical_bits"}),
        "smp.c": (
            {b"scene_smp_invalidate", b"scene_secondary_main", b"scene_cpu_init", b"scene_cpu_count",
             b"scene_cpu_current", b"scene_cpu_identity", b"scene_cpu_run_all", b"scene_arch_secondary_entry",
             b"scene_arch_cpu_relax", b"scene_arch_poll_invalidation", b"scene_arch_kick_cpu",
             b"scene_arch_job_pending", b"scene_arch_store_fence"},
            {b"scene_arch_apic_ready", b"scene_arch_apic_uid", b"scene_arch_apic_secondary",
             b"scene_arch_apic_current", b"scene_arch_apic_send", b"scene_arch_apic_id",
             b"scene_secondary_stack", b"scene_secondary_descriptors", b"scene_secondary_switch",
             b"scene_clock_join_cpus", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_parallel_init", b"scene_parallel_dispatch", b"scene_arch_context_init",
             b"scene_arch_interrupts_enabled", b"scene_arch_enable_and_wait", b"scene_arch_halt_forever",
             b"scene_boot_start_cpu", b"scene_clock_ready", b"scene_clock_monotonic_ns", b"scene_arch_idt_load",
             b"scene_arch_interrupts_enable", b"scene_arch_interrupts_disable", b"scene_log_u64",
             b"scene_panic", b"scene_paging_is_owned"},
            set()),
        "parallel.c": (
            {b"scene_parallel_info", b"scene_thread_parallel_cpus", b"scene_thread_set_affinity",
             b"scene_thread_parallel_for", b"scene_parallel_publish", b"scene_parallel_priority",
             b"scene_parallel_state", b"scene_parallel_remove", b"scene_parallel_current",
             b"scene_parallel_suspend", b"scene_parallel_service", b"scene_parallel_block",
             b"scene_parallel_wake", b"scene_parallel_defer_end", b"scene_parallel_start",
             b"scene_parallel_init", b"scene_parallel_dispatch", b"scene_parallel_tick",
             b"scene_parallel_collect", b"scene_parallel_watchdog"},
            {b"scene_arch_cpu_relax", b"scene_arch_poll_invalidation", b"scene_arch_kick_cpu",
             b"scene_arch_store_fence", b"scene_arch_context_switch", b"scene_arch_interrupts_save",
             b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_arch_local_timer_configure", b"scene_arch_local_timer_current_count",
             b"scene_arch_local_timer_stop", b"scene_cpu_count", b"scene_cpu_current", b"scene_cpu_run_all",
             b"scene_thread_create_parallel", b"scene_thread_preempt_depth", b"scene_thread_exit",
             b"scene_thread_join_until", b"scene_thread_current", b"scene_parallel_complete",
             b"scene_space_switch", b"scene_clock_monotonic_ns", b"scene_panic", b"scene_timer_frequency"},
            {b"scene_local_timer_measure_frequency", b"scene_local_timer_one_shot_count",
             b"scene_local_timer_periodic_count", b"lock_queue", b"unlock_queue", b"wake_idle", b"calibrate",
             b"choose", b"run_slice"}),
        "thread.c": (
            {b"scene_thread_create_parallel", b"scene_thread_get_parallel_info", b"scene_thread_init",
             b"scene_thread_create", b"scene_thread_create_with_priority", b"scene_thread_create_in_space",
             b"scene_thread_set_priority", b"scene_thread_preempt_disable", b"scene_thread_preempt_enable",
             b"scene_thread_preempt_depth", b"scene_thread_use_local_timer", b"scene_thread_uses_local_timer",
             b"scene_thread_preemption_start", b"scene_thread_preemption_stop",
             b"scene_thread_preemption_get_info", b"scene_thread_yield", b"scene_thread_idle_once",
             b"scene_thread_exit", b"scene_thread_reap", b"scene_thread_sleep_until",
             b"scene_thread_join_until", b"scene_thread_join", b"scene_thread_get_info",
             b"scene_thread_current", b"scene_thread_count", b"scene_thread_worker_capacity",
             b"scene_thread_wait", b"scene_thread_wait_until", b"scene_thread_cancel_wait",
             b"scene_wait_queue_wake_one", b"scene_wait_queue_wake_all", b"scene_wait_queue_pending",
             b"scene_thread_create_process", b"scene_thread_reap_process", b"scene_condition_lock",
             b"scene_condition_unlock", b"scene_thread_can_wait", b"scene_thread_bootstrap",
             b"scene_thread_on_wait_ipi", b"scene_thread_on_wait_tick", b"scene_thread_on_timer_return",
             b"scene_thread_user_cpus", b"scene_thread_user_affinity", b"scene_thread_user_service",
             b"scene_thread_user_return", b"scene_thread_user_set_affinity", b"scene_thread_exit_locked",
             b"scene_parallel_complete"},
            {b"scene_arch_cpu_relax", b"scene_arch_poll_invalidation", b"scene_arch_kick_cpu",
             b"scene_arch_context_init", b"scene_arch_context_prepare", b"scene_arch_context_switch",
             b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore", b"scene_arch_interrupts_enabled",
             b"scene_arch_enable_and_wait", b"scene_clock_ready", b"scene_clock_monotonic_ns",
             b"scene_cpu_current", b"scene_heap_allocate", b"scene_heap_free", b"scene_panic",
             b"scene_paging_map_new", b"scene_paging_unmap", b"scene_paging_translate",
             b"scene_paging_is_owned", b"scene_physical_free", b"scene_parallel_info",
             b"scene_thread_parallel_cpus", b"scene_timer_frequency", b"scene_timer_due",
             b"scene_timer_next_deadline", b"scene_timer_run_due_limit", b"scene_parallel_collect",
             b"scene_parallel_publish", b"scene_parallel_priority", b"scene_parallel_state",
             b"scene_parallel_remove", b"scene_parallel_current", b"scene_parallel_suspend",
             b"scene_parallel_service", b"scene_parallel_block", b"scene_parallel_wake",
             b"scene_parallel_defer_end", b"scene_parallel_start", b"scene_local_timer_claim",
             b"scene_local_timer_owned", b"scene_local_timer_begin_idle", b"scene_local_timer_end_idle",
             b"scene_space_pin", b"scene_space_unpin", b"scene_space_switch"},
            {b"local_thread", b"thread_at", b"grow_workers", b"trim_workers", b"stack_guard", b"find_slot",
             b"lock_waits", b"unlock_waits", b"accept_notifications", b"unblock", b"expire_locked",
             b"expire_waits", b"first_ready", b"next_ready", b"switch_to", b"release_stack", b"thread_start",
             b"valid_priority", b"create_worker", b"create_in_space", b"can_schedule", b"can_change_preemption",
             b"rotate_worker", b"export_user", b"idle_deadline", b"reap_locked", b"reap_owned", b"queue_valid",
             b"block_locked", b"join_locked", b"notify_waiters"}),
    }
    ipc_data = {b"writable": 0}
    if test == "ipc":
        expected["ipc.c"][0].update({b"scene_test_ipc_cpus", b"scene_test_ipc_blocked_senders"})
        expected["ipc.c"][1].update({b"scene_cpu_current", b"scene_wait_queue_pending"})
        ipc_data.update({b"send_cpus": 16, b"receive_cpus": 24})
    check_slabs = SLAB_CHECK in variants.get("program.c", ())
    if check_slabs:
        expected["program.c"][1].add(b"scene_slab_stats")
    program_calls = {"programs": b"scene_program_self_test", "network": b"scene_entropy_stop",
                     "audio": b"scene_test_audio_results", "files": b"scene_test_disk_coverage",
                     "shell": b"scene_test_stream_coverage"}
    if test in program_calls:
        expected["program.c"][1].add(program_calls[test])
    if test == "smp":
        expected["thread.c"][1].add(b"scene_test_wait_gap")
    if test == "pic":
        expected["interrupts.c"][1].remove(b"scene_arch_apic_init")
    if test == "pci":
        expected["arch/pci.c"][0].add(b"pci_test_mcfg")
        expected["arch/pci.c"][1].update({b"scene_paging_map_new", b"scene_paging_query_flags"})
    if test == "block":
        expected["block.c"][0].update({b"scene_test_block_pending", b"scene_test_block_balanced"})
        expected["block.c"][1].add(b"scene_cpu_current")
    if test == "audio":
        expected["audio.c"][0].add(b"scene_test_audio_results")
        expected["audio.c"][1].update({b"scene_heap_allocated_bytes", b"scene_log_u64", b"scene_pci_release",
                                      b"scene_pci_msix_detach", b"scene_pci_msi_detach"})
    # Distinguish imported objects from functions and public BSS from private storage.
    exported_data = {"drivers/pci.c": {b"pci_boot": 24}}
    external_data = {
        "nic.c": {b"virtio_net", b"e1000"},
        "pci_driver.c": {b"pci_boot"},
        "exceptions.c": {b"scene_exception_stubs"},
        "interrupts.c": {b"scene_interrupt_stubs", b"scene_message_stubs"},
    }
    # Eight CPU descriptor blocks, each with a 32 KiB ring 0 stack and four 16 KiB ISTs.
    ap_stacks = 8 * (160 + 32768 + 4 * 16384)
    vfs_data = {b"archive": 0, b"disk": 8, b"volume": 48, b"mounted": 112, b"active_files": 120,
                b"first_waiter": 128, b"last_waiter": 136, b"volume_busy": 144, b"stamps": 152,
                b"last_cookie": 2200, b"next_stamp": 2208}
    vfs_messages = b""
    if "vfs.c" in variants:
        expected["vfs.c"][1].add(b"scene_log_u64")
        if test == "shell":
            expected["vfs.c"][0].add(b"scene_test_stream_coverage")
            vfs_data = {n: off + 24 for n, off in vfs_data.items()}
            vfs_data.update({b"stream_cpus": 0, b"live_pipes": 16})
            vfs_messages = (b"Unreleased shell pipes\0Pipe read CPU mask: \0Pipe write CPU mask: \0"
                            b"Archive read CPU mask: \0All shell pipes reclaimed\0")
        else:
            expected["vfs.c"][0].add(b"scene_test_disk_coverage")
            vfs_data = {n: off + 16 if off >= 128 else off for n, off in vfs_data.items()}
            vfs_data.update({b"disk_readers": 128, b"disk_writers": 136})
            vfs_messages = b"FAT32 read CPU mask: \0FAT32 write CPU mask: \0"
    globals_by_unit = {
        "limine_boot.c": {b"primary_framebuffer": 0},
        "main.c": {b"timer_callback_results": 0, b"timer_callback_count": 8, b"irq_probe_count": 16,
                   b".static.0001": 24},
        "ipc.c": ipc_data,
        "process.c": {b"processes": 0, b"exits": 8, b"count": 24},
        "program.c": {b"root": 0, b"init": 24592, b"network": 24600, b"automation": 24608},
        "request.c": {b"requests": 0, b"incoming": 8, b"services": 24},
        "vfs.c": vfs_data,
        "virtio_gpu.c": {b"pci": 0, b"controlq": 120, b"cursorq": 144, b"fb": 168, b"primary": 208,
                         b"sequence": 216, b"frame_sent": 224, b"partial_sent": 232, b"depth_capable": 240,
                         b"depth_ready": 248, b"depth_failed": 256, b"projected": 264, b"reported_width": 272,
                         b"reported_layers": 280},
        "display.c": {b"screen": 0, b"firmware": 8, b"gpu": 16, b"owner": 24, b"pending": 32,
                      b"parallel_reported": 40, b"buffered": 48, b"pointer_x": 88, b"pointer_y": 96},
        "usb.c": {b"host": 0, b"worker": 1112, b"retiring": 1120, b"inputs": 1128, b"keyboard": 2568,
                  b"keys": 2688, b"pointer": 2696, b"debounce": 2704, b"retries": 3224},
        "audio.c": {b"output": 0, b"voices": 112, b"worker": 688, b"online": 696, b"retiring": 704,
                    b"played": 712, b"notifications": 720, b"mixed_periods": 728},
        "virtio_rng.c": {b"device": 0, b"queue": 120, b"cursor": 144, b"available": 152, b"failed": 160},
        "virtio_net.c": {b"pci": 0, b"rx": 120, b"tx": 144, b"busy": 168},
        "e1000.c": {b"owner": 0, b"dma": 8, b"registers": 40, b"receive_head": 48, b"transmit_head": 56,
                    b"transmit_tail": 64, b"master": 72, b"fragment": 80},
        "nic.c": {b"driver": 0, b"owner": 8, b"info": 16, b"frame": 56, b"held": 1576, b"failed": 1584},
        "virtio_block.c": {b"disk": 0},
        "ahci.c": {b"disk": 0},
        "arch/pci.c": {b"ecam": 0, b"ecam_count": 512, b"ports": 520, b"windows": 536,
                       b"window_count": 544, b"use_ports": 552},
        "drivers/pci.c": {b"devices": 0},
        "pci_driver.c": {b"owners": 0, b"regions": 8},
        "block.c": {b"service": 0},
        "descriptors.c": {b"cpus": 0, b"ap_stacks": ap_stacks},
        "apic.c": {b"topology": 0, b"local_apic": 3416, b"bootstrap_apic_id": 3424, b"apic_ready": 3432},
        "exceptions.c": {b"interrupt_descriptor_table": 0},
        "interrupts.c": {b"messages": 0},
        "hpet.c": {b"hpet_base": 0, b"hpet_frequency_hz": 8, b"hpet_ready": 16},
        "irq.c": {b"registrations": 0, b"registration_count": 256},
        "ps2_keyboard.c": {b"decoder": 0, b"leds": 120, b"received_scancodes": 136, b"initialized": 144},
        "ps2_mouse.c": {b"decoder": 0, b"initialized": 32, b"received_packets": 40},
        "timer.c": {b"elapsed_ticks": 0, b"configured_frequency": 8},
        "serial.c": {b"serial_available": 0, b"receiver": 8},
        "console.c": {b"ring": 0, b"head": 8192, b"count": 8200, b"active": 8208, b"lost": 8216, b"busy": 8224,
                      b"readable": 8232, b"readers": 8248, b"line": 8264},
        "clock.c": {b"counter_origin": 0, b"counter_frequency_hz": 8, b"using_hpet": 16, b"clock_ready": 24,
                    b"clock_diagnostics": 32, b"published_ns": 64, b"cpu_sync": 72, b"synchronized_count": 200},
        "local_timer.c": {b"counter_frequency": 0, b"last_reload": 8, b"delivered_interrupts": 16, b"timer_mode": 24,
                          b"ready": 32, b"calibrated_with_hpet": 40, b"always_running": 48, b"scheduler_owned": 56,
                          b"idle_armed": 64, b"restart_pending": 72, b"periodic_count": 80, b"last_progress": 88,
                          b"scheduler_ticks": 96, b"idle_wakeups": 104, b"fallbacks": 112},
        "timer_queue.c": {b"initial_slots": 0, b"segments": 1536, b"segment_count": 2544,
                          b"capacity": 2552, b"timer_count": 2560, b"next_serial": 2568},
        "guard.c": {b"next_ticket": 0, b"serving": 8, b"depth": 16},
        "slab.c": {b"usage": 0},
        "heap.c": {b"first_block": 0, b"last_block": 8, b"allocated_bytes": 16, b"heap_ready": 24},
        "input.c": {b"initial": 0, b"extras": 3080, b"available": 3088, b"head": 3096, b"tail": 3104,
                    b"capacity": 3112, b"pending": 3120, b"next_sequence": 3128, b"dropped_events": 3136,
                    b"primary_gap": 3144, b"input_waiters": 3152, b"resizing": 3168, b"pressure": 3176,
                    b"last_activity": 3184, b"subscribers": 3192},
        "physical.c": {b"regions": 0, b"region_count": 2048, b"region_hint": 2056, b"free_pages": 2064,
                       b"metadata_pages": 2072, b"reserved_pages": 2080, b"hhdm_offset": 2088},
        "paging.c": {b"direct_map_offset": 0, b"physical_limit": 8, b"root_physical_address": 16,
                     b"root_control_flags": 24, b"paging_ready": 32, b"paging_owned": 40, b"clone_records": 48,
                     b"clone_record_count": 24624, b"owned_tables": 24632, b"spaces": 24640, b"active": 24648},
        "smp.c": {b"cpus": 0, b"index_by_id": 192, b"kernel_cr3": 448, b"initialized": 456, b"running": 464,
                  b"current_job": 472, b"current_context": 480},
        "parallel.c": {b"dispatchers": 0, b"workers": 4864, b"available": 7424, b"completed": 7432,
                       b"lock_next": 7440, b"lock_owner": 7448},
        "thread.c": {b"bootstrap": 0, b"initial_workers": 720, b"groups": 6480, b"worker_capacity": 6512,
                     b"initialized": 6520, b"in_idle": 6528, b"current_slot": 6536, b"pending_export": 6544,
                     b"thread_count": 6552, b"next_id": 6560, b"preemption": 6568, b"sleepers": 6632, b"phase": 6648,
                     b"next_wait_ticket": 6656, b"serving_wait_ticket": 6664, b"wait_depth": 6672, b"waiting": 6704,
                     b"bsp_notifications": 6968, b"finite_waits": 6976, b"finite_ap_waits": 6984},
    }
    initialized = {
        "request.c": ({b"next_token": 0}, struct.pack("<Q", 1)),
        "process.c": ({b"process_cache": 0, b"next_pid": 32}, struct.pack("<QQ16xQ", 3160, 8, 1)),
        # 32-byte slab cache, two 96-byte inputs, the serial pointer and the output handle.
        "vfs.c": ({b"file_cache": 0, b"console_in": 32, b"recovery_in": 128, b"serial_input": 224,
                   b"console_out": 232}, struct.pack("<QQ220xI88x", 96, 8, 1)),
        "pci_driver.c": ({b"next_handle": 0, b"next_cookie": 8}, struct.pack("<QQ", 1, 1)),
        "heap.c": ({b"committed_end": 0}, struct.pack("<Q", 0xffffc00000000000)),
        "input.c": ({b"next_id": 0}, struct.pack("<Q", 1)),
        # The initial range excludes the low MiB. All 63 unused slots must be zero.
        "physical.c": ({b"early": 0, b"early_count": 1024}, struct.pack("<QQ1008xQ", 0, 256, 1)),
        "paging.c": (paging_data, paging_image),
        "smp.c": ({b"online": 0}, struct.pack("<Q", 1)),
        "interrupts.c": ({b"interrupt_mask": 0}, struct.pack("<H", 0xffff)),
    }
    # Most final variables occupy one rounded scalar slot. These units
    # instead end with arrays or records whose full extent is required.
    bss_sizes = {"limine_boot.c": 40, "main.c": 24 + 7424, "ipc.c": 32 if test == "ipc" else 16,
                 "request.c": 64,
                 "console.c": 12400, "guard.c": 48, "slab.c": 16, "input.c": 3768, "paging.c": 24712,
                 "exceptions.c": 4096, "interrupts.c": 512, "descriptors.c": ap_stacks + 7 * 32768,
                 "virtio_block.c": 184, "ahci.c": 128, "usb.c": 3296,
                 "drivers/pci.c": 32, "block.c": 96 if test == "block" else 64}
    local_export_calls = {
        "limine_boot.c": {b"scene_boot_protocol_supported"},
        "ipc.c": {b"scene_mailbox_forget"},
        "process.c": {b"scene_process_spawn_args", b"scene_process_spawn_streams", b"scene_process_current",
                      b"scene_process_try_wait", b"scene_process_files"},
        "fat_name.c": {b"fat_make_alias", b"fat_match", b"fat_short_text"},
        "fat_transaction.c": {b"fat_room"},
        "vfs.c": {b"scene_files_valid_streams"},
        "virtio_gpu.c": {b"scene_virtio_gpu_spatial", b"scene_virtio_gpu_stop"},
        "display.c": {b"scene_display_init"},
        "keymap.c": {b"scene_key_action", b"scene_key_symbol"},
        "xhci.c": {b"xhci_disable", b"xhci_interrupt_in"},
        "hda.c": {b"hda_stop"},
        "audio.c": {b"scene_audio_release"},
        "virtio_rng.c": {b"scene_entropy_stop"},
        "nic.c": {b"scene_nic_stop"},
        "virtio_pci.c": {b"virtio_healthy"},
        "arch/pci.c": {b"pci_open", b"pci_close"} if test == "pci" else set(),
        "drivers/pci.c": {b"pci_known", b"pci_decode_bars", b"pci_capabilities"},
        "block.c": {b"scene_block_active"},
        "apic.c": {b"scene_arch_apic_current", b"scene_arch_local_timer_pending", b"scene_arch_local_timer_stop"},
        "exceptions.c": {b"scene_arch_idt_load", b"scene_arch_idt_set_gate"},
        "interrupts.c": {b"scene_arch_interrupts_save", b"scene_arch_interrupts_restore",
                         b"scene_arch_local_apic_id", b"scene_arch_interrupts_enable", b"scene_arch_interrupts_disable"},
        "madt.c": {b"madt_locate"},
        "key_state.c": {b"key_modifiers"},
        "ps2_controller.c": {b"scene_ps2_device_read", b"scene_ps2_status", b"scene_ps2_read_data"},
        "serial.c": {b"scene_serial_write_char"},
        "clock.c": {b"scene_clock_monotonic_ns"},
        "local_timer.c": {b"scene_local_timer_stop"},
        "timer_queue.c": {b"scene_timer_schedule_at", b"scene_timer_run_due_limit"},
        "input.c": {b"scene_input_reserve", b"scene_input_trim", b"scene_input_pop", b"scene_input_wait_until"},
        "initramfs.c": {b"scene_initramfs_lookup"},
        "physical.c": {b"scene_physical_allocate_contiguous", b"scene_physical_free_contiguous"},
        "paging.c": {b"scene_space_current"},
        "smp.c": {b"scene_cpu_current", b"scene_arch_cpu_relax", b"scene_arch_job_pending", b"scene_arch_store_fence"},
        "parallel.c": {b"scene_thread_parallel_cpus", b"scene_parallel_current", b"scene_parallel_suspend"},
        "thread.c": {b"scene_thread_create_with_priority", b"scene_thread_create_in_space", b"scene_thread_yield",
                     b"scene_thread_exit", b"scene_thread_join_until", b"scene_thread_wait_until",
                     b"scene_wait_queue_wake_one", b"scene_thread_can_wait", b"scene_thread_on_wait_ipi",
                     b"scene_thread_user_cpus", b"scene_thread_exit_locked"},
    }
    priorities = struct.pack("<4I", 1, 3, 2, 3)
    # File-scope arrays have their own symbol. The local threshold table
    # in choose() instead shares a section symbol with the diagnostics.
    readonly_data = {
        "main.c": ({b"timer_marker_first": 0, b"timer_marker_second": 4, b"timer_marker_cancelled": 8},
                   struct.pack("<3I", 1, 2, 3), 4, set()),
        "fat_name.c": ({b"folding": 0, b"offsets": 3364}, pools["fat_name.c"], 4, {3360}),
        # Keep the exact literal offsets past the zero sector and embedded NULs.
        "fat_transaction.c": ({}, b"SCNJNL01\0" + bytes(512) + b"\xeb\x58\x90SCENEOS \0\x01\0\x06\0\0"
                              b")ENCSSCENE DATA FAT32   \0", 1, {0, 9, 521, 533, 538}),
        "fat32.c": ({b"dot": 544, b"dotdot": 556}, b"FAT32 resumed cluster release: \0" + bytes(512) +
                    b".          \0..         \0", 1, {0, 32}),
        "virgl.c": ({b"vertex": 0, b"fragment": 59, b"quad_vertex": 356, b"quad_fragment": 466},
                    pools["virgl.c"], 4, {676}),
        "usb_hid.c": ({}, pools["usb_hid.c"], 4, {0, 408}),
        "keymap.c": ({b"us_symbols": 0, b"de_symbols": 848, b"de_altgr": 1696, b"ar_symbols": 2120,
                      b"intl_altgr": 2968, b"latin": 3860}, pools["keymap.c"], 4, {3816}),
        "elf.c": ({b"thread_pointer": 0}, struct.pack("<Q", (1 << 47) - 19 * 4096), 8, set()),
        "thread.c": ({b"minimum_priority": 0}, priorities, 4, set()),
        "context.c": ({b"initial_fx": 0}, struct.pack("<H22xI484x", 0x037f, 0x1f80), 16, set()),
        "parallel.c": ({}, b"Parallel worker still executing\0" + priorities, 4, {0, 32}),
    }
    constants = {
        "limine_boot.c": (b"console\0pci=ports\0video=virtio\0video=virgl\0disk=virtio\0disk=ahci\0"
                          b"input=usb\0audio=hda\0net=virtio\0net=e1000\0"),
        "main.c": b"".join(s + b"\0" for s in re.findall(rb'"([^"\n]*)"', entry) if s != b"int3"),
        "process.c": (b"System call outside a user process\0Wrong user process context\0"
                      b"Process address space teardown failed\0Process teardown failed\0Process exit outside BSP\0"
                      b"Invalid process exit\0Process worker still live\0"),
        "program.c": (b"/bin/desktop\0/bin/sh\0/bin/intent\0/bin/pkg\0/bin/ld-scene\0Cannot register desktop\0"
                      b"Lost user argument copy\0Boot initramfs: ready\0console\0COM1 input: IRQ 4 ready\0"
                      b"idle\0No console input available\0" +
                      (b"ELF64 and initramfs self-test failed\0" if test == "programs" else b"") +
                      b"/bin/init\0Cannot register init\0/bin/aid\0Cannot start automation service\0"
                      b"/bin/netd\0Cannot register network service\0Network device unavailable\0"
                      b"HDA output unavailable\0USB input controller unavailable\0Automation service fault: \0" +
                      (b"Automation service failed\0" if check_slabs else b"") +
                      b"Automation service reaped\0Network service exit: \0Network service fault: \0"
                      b"Network DMA released\0" + (b"Network cleanup failed\0" if test == "network" else b"") +
                      b"Init status: \0Init fault plus one: \0Init fault address: \0Init failed\0" +
                      (b"Leaked objects after user program exit\0Process and file slab reclamation: verified\0"
                       if check_slabs else b"") + b"Init process reaped\0"),
        "fat32.c": b"Lost FAT alias map\0",
        "fat_transaction.c": (b"SCNJNL01\0FAT recovery buffer lost\0FAT32 recovered sectors: \0"
                              b"SCNJNL01\0FAT transaction buffer lost\0"),
        "vfs.c": (vfs_messages + b"SCENEOS-DATA-0001\0VFS: mounted FAT32 at /data\0VFS: boot archive only\0"
                  b"VFS: queued disk service ready\0Cannot stop disk after failed init launch\0"
                  b"/\0/bin\0/share\0/data\0/data\0Open file reference underflow\0Cannot release pipe\0"
                  b"Cannot release open file\0/\0Recovery console: COM1 input on IRQ 4\0"
                  b"Unregistered descriptor table\0/\0bin\0data\0share\0/bin\0/share\0/data\0VFS call on wrong CPU\0"),
        "display.c": (b"Display copy CPUs: \0Display worker threads joined\0"
                      b"VirGL lost, continuing on firmware framebuffer\0virtio-gpu: presentation failed\0"),
        "virtio_gpu.c": (b"virtio-gpu: command timeout \0virtio-gpu: invalid completion for \0"
                         b"virtio-gpu: rejected response \0virtio-gpu: VirGL GLSL \0SceneOS\0"
                         b"virtio-gpu: VirGL depth readback mismatch\0virtio-gpu: VirGL near and far depth verified\0"
                         b"virtio-gpu: VirGL readback mismatch\0virtio-gpu: VirGL perspective frame complete\0"
                         b"virtio-gpu: VirGL rendered logical width \0virtio-gpu: VirGL composed layers \0"
                         b"virtio-gpu: reset failed, resources remain pinned\0virtio-gpu: MSI-X ready\0"
                         b"virtio-gpu: polling ready\0virtio-gpu: scanout width \0virtio-gpu: scanout height \0"
                         b"virtio-gpu: device released, heap, tables and pages restored\0"
                         b"virtio-gpu: initialization failed\0virtio-gpu: non-VGA device absent\0"
                         b"virtio-gpu: recovery MSI-X interrupts \0virtio-gpu: reset recovered, VirGL region replayed\0"
                         b"virtio-gpu: reset recovered, full scanout restored\0"
                         b"virtio-gpu: partial VirGL draw and readback complete\0"
                         b"virtio-gpu: partial transfer and flush complete\0virtio-gpu: first present, MSI-X interrupts \0"),
        "usb.c": (b"USB HID keyboard port: \0USB HID mouse port: \0USB HID absolute pointer port: \0"
                  b"USB detached port: \0USB unsupported or failed port: \0USB keyboard LED state: \0"
                  b"USB input online, MSI-X interrupts: \0USB input controller failed\0"
                  b"USB retained controller DMA after failed reset\0USB retained controller DMA after failed start\0"
                  b"xHCI: MSI-X ready\0xHCI: polling ready\0"),
        "xhci.c": (b"xHCI interrupt transfer error: \0Unexpected xHCI event: \0xHCI control transfer error: \0"
                   b"xHCI command error: \0xHCI completion timeout or invalid event\0"),
        "hda.c": b"HDA codec: \0HDA output converter: \0HDA output pin: \0",
        "audio.c": (b"HDA mixer missed DMA guard\0HDA playback stopped after device error\0"
                    b"HDA retained DMA after failed reset\0" +
                    (b"HDA ownership rollback failed\0HDA reset, DMA and interrupt release verified\0"
                     if test == "audio" else b"") +
                    b"HDA startup cleanup incomplete\0HDA output: MSI ready\0HDA output: polling ready\0"
                    b"Lost audio queue\0Cannot protect audio submission\0" +
                    (b"Leaked audio stream\0Audio periods with concurrent producers: \0"
                     b"HDA completion interrupts: \0All audio queues reclaimed\0" if test == "audio" else b"")),
        "virtio_rng.c": b"virtio-rng: MSI-X ready\0virtio-rng: polling ready\0virtio-rng unavailable\0",
        "virtio_net.c": b"virtio-net: MSI-X ready\0virtio-net: polling ready\0",
        "e1000.c": b"e1000: polling ready\0",
        "nic.c": b"Network DMA retained after failed shutdown\0Network queue stopped after device error\0",
        "acpi.c": b"RSD PTR \0XSDT\0RSDT\0",
        "exceptions.c": (b"\0[EXCEPTION] processor exception\0Vector: \0Error code: \0Instruction pointer: \0Flags: \0"
                         b"IST index: \0Fault address: \0Page fault cause: protection violation\0"
                         b"Page fault cause: non-present page\0Page fault access: write\0Page fault access: read\0"
                         b"Page fault privilege: user\0Page fault privilege: supervisor\0"),
        "interrupts.c": (b"Local APIC + IOAPIC\0" b"8259A PIC\0Invalid hardware user frame\0"
                         b"System call outside a user process\0"),
        "apic.c": (b"IPI delivery stalled\0APIC\0Local APIC identity differs from CPUID\0"
                   b"MADT processors: \0MADT enabled processors: \0MADT IOAPICs: \0"),
        "arch/pci.c": (b"MCFG\0PCI ECAM windows: \0PCI config: CF8/CFC\0Invalid PCI control write\0"
                       b"Invalid PCI BAR write\0Lost PCI configuration mapping\0" + (b"MCFG\0" if test == "pci" else b"")),
        "drivers/pci.c": b"Failed to release PCI inventory\0",
        "virtio_block.c": (b"Virtio block reset failed, resources remain pinned\0Virtio block: MSI-X queue ready\0"
                           b"Virtio block: polling queue ready\0Virtio block sectors: \0"),
        "ahci.c": (b"AHCI reset and disk re-identification complete\0AHCI offline, retaining DMA until safe shutdown\0"
                   b"AHCI resources retained after failed shutdown\0AHCI: MSI ready\0AHCI: polling ready\0AHCI sectors: \0"),
        "pci_driver.c": (b"Invalid PCI resource ownership\0PCI BAR restoration failed\0PCI command restoration failed\0"
                         b"Lost PCI MMIO mapping\0Cannot disable invalid MSI-X route\0Cannot disable MSI\0"
                         b"Cannot restore MSI registers\0Lost PCI DMA pages\0"),
        "ata.c": (b"ATA command failed, status: \0ATA error register: \0ATA data timeout, status: \0"
                  b"ATA ready timeout, status: \0ATA elapsed ns: \0"),
        "block.c": (b"Block flush failed: \0Block write failed at LBA: \0Block read failed at LBA: \0"
                    b"Block device error: \0Cannot retire block worker\0"),
        "hpet.c": b"HPET\0",
        "madt.c": b"APIC\0",
        "ps2_keyboard_protocol.c": bytes.fromhex("e1 1d 45 e1 9d c5"),
        "log.c": b"0123456789abcdef\0\n\0" b"0x\0\n\0\n\0\n[PANIC] \0\n\0",
        "console.c": b"\b \b\0^C\0\n\0",
        "timer_queue.c": b"Timer segment accounting mismatch\0Timer segment ownership lost\0",
        "guard.c": (b"Memory scheduling exclusion failed\0Unbalanced memory lock\0"
                    b"Unbalanced memory scheduling exclusion\0"),
        "slab.c": b"Full slab on partial list\0Slab bitmap out of range\0Slab frame ownership lost\0",
        "heap.c": b"Kernel heap page ownership lost\0",
        "input.c": (b"Input subscription rollback failed\0Input subscription storage lost\0"
                    b"Input storage ownership lost\0Input queue already initialized\0"),
        "initramfs.c": b"070701\0TRAILER!!!\0",
        "regions.c": b"Lost private region mapping\0Linker region changed during sealing\0",
        "elf.c": b"/bin/ld-scene\0",
        "smp.c": b"Skipping CPU absent or disabled in MADT: \0TLB shootdown timeout\0CPU job failed to join\0",
        "parallel.c": b"Invalid AP continuation\0Unmatched AP wake\0Unsafe AP context switch\0Parallel slice join lost\0",
        "thread.c": (b"Thread group release failed\0Unexpected BSP wait notification\0Process export missed bootstrap\0"
                     b"Thread stack release failed\0Invalid initial thread continuation\0Invalid parallel completion\0"
                     b"Invalid preemption state\0Invalid user migration\0Invalid process service handoff\0"
                     b"Process returned on wrong CPU\0Exit with interrupts disabled\0Exited AP worker resumed\0"
                     b"Invalid thread exit context\0Invalid locked exit context\0Thread exit has no runnable successor\0"
                     b"Exited thread resumed\0Invalid wait transition\0Invalid join notification\0"),
        "paging.c": (b"Page table ownership mismatch\0Cannot roll back address space\0Invalid private mapping\0"
                     b"Address space release failed\0Address space reference underflow\0"),
        "clock.c": (b"CPU clock survey timeout\0HPET\0calibrated TSC\0unavailable\0invalid frequency\0"
                    b"unmeasured\0within tolerance\0mismatch\0unknown\0"),
    }
    result = {}
    for source, (_, key, _) in KERNEL_C.items():
        if source in variants:
            key = variants[source][0]
        raw = files[key]
        writable, image = initialized.get(source, ({}, b""))
        callbacks = {}
        exported_ro = {}
        if source in drivers:
            name, base = drivers[source]
            exported_ro[name] = base
            callbacks = {base + i * 8: method for i, method in enumerate(methods)}
        addresses = {224: b"console_in"} if source == "vfs.c" else {}
        requests = source == "limine_boot.c"
        placed = tuple((name.encode(), 16, pools[name]) for name, _ in REQUESTS) if requests else ()
        code, literals, bss, symbols, rels = object_parts(raw, initialized=image, callbacks=callbacks,
                                                        addresses=addresses, named=placed)
        if requests:
            check_requests(raw, symbols)
        check_instructions(code, symbols, source, key)
        if source == "main.c":
            # The boot info must have static lifetime and occupy the full record.
            index = symbols.index((b".static.0001", 1, 3, 24))
            symtab = struct.unpack_from("<Q", raw, 64 + 5 * 64 + 24)[0]
            if struct.unpack_from("<Q", raw, symtab + index * 24 + 16)[0] != 7424:
                raise ValueError(f"invalid static boot info size in {key}")
        tls_size = struct.unpack_from("<Q", raw, 64 + 9 * 64 + 32)[0]
        exports, imports, private = expected[source]
        variables = globals_by_unit.get(source, {})
        public = exported_data.get(source, {})
        tables = external_data.get(source, set())
        strings = constants.get(source, b"")
        readonly, prefix, required_align, references = readonly_data.get(source, ({}, b"", 1, set()))
        alignment = struct.unpack_from("<Q", raw, 64 + 2 * 64 + 48)[0]
        offsets = references | ({len(prefix)} if strings else set())
        offsets.update(len(prefix) + i + 1 for i, byte in enumerate(strings[:-1]) if not byte)
        callees = imports | private | local_export_calls.get(source, set())
        expected_pool = prefix + strings
        if callbacks:
            # The driver methods are reached through the table in another translation unit.
            callees.difference_update(methods)
            required_align = 8
            expected_pool = expected_pool.ljust(min(callbacks), b"\0") + bytes(len(callbacks) * 8)
        if source in ("tsc.c", "context.c", "apic.c"):
            # cpuid.h also defines this unused static inline function.
            callees.remove(b"x86_physical_bits")
        if source == "parallel.c":
            callees.remove(b"scene_local_timer_one_shot_count")
        calls = {(4, n) for n in callees}
        bss_alignment = struct.unpack_from("<Q", raw, 64 + 3 * 64 + 48)[0]
        required_bss_align = 16 if source in ("descriptors.c", "thread.c", "parallel.c") else 8
        expected_bss = bss_sizes.get(source, max(variables.values(), default=-8) + 8)
        data = {(2, n) for n in variables.keys() | public.keys() | writable.keys() | readonly.keys() | tables}
        if requests:
            data.update((2, name) for name, (section, _, _) in REQUEST_OBJECTS.items() if section == 11)
        if (not code or literals != expected_pool or alignment != required_align or
                bss != expected_bss or bss_alignment != required_bss_align or tls_size or
                symbols[:2] != [(b"", 0, 0, 0), (b"", 3, 2, 0)] or
                len(symbols) != 2 + (len(REQUEST_OBJECTS) if requests else 0) +
                sum(map(len, (exports, imports, private, variables, public, writable, readonly, tables, exported_ro))) or
                any(off >= len(code) for _, _, sec, off in symbols if sec == 1) or
                {n for n, binding, sec, _ in symbols if (binding, sec) == (18, 1)} != exports or
                {n for n, binding, sec, _ in symbols if (binding, sec) == (2, 1)} != private or
                {n for n, binding, sec, _ in symbols if (binding, sec) == (18, 0)} != imports or
                {n for n, binding, sec, _ in symbols if (binding, sec) == (17, 0)} != tables or
                {n: off for n, binding, sec, off in symbols if (binding, sec) == (1, 2)} != readonly or
                {n: off for n, binding, sec, off in symbols if (binding, sec) == (17, 2)} != exported_ro or
                {n: off for n, binding, sec, off in symbols if (binding, sec) == (1, 3)} != variables or
                {n: off for n, binding, sec, off in symbols if (binding, sec) == (17, 3)} != public or
                (not requests and {n: off for n, binding, sec, off in symbols if (binding, sec) == (1, 10)} != writable) or
                {(kind, symbols[i][0]) for _, kind, i, _ in rels if i != 1} != calls | data or
                {(kind, add + 4) for _, kind, i, add in rels if i == 1} != {(2, i) for i in offsets}):
            raise ValueError(f"unexpected freestanding symbols or dependencies in {key}")
        result[source] = raw
    print(f"Verified {len(result)} freestanding kernel C objects from the guest ({test or 'normal'})")
    return result


def link_kernel(build: Path, units: dict[str, bytes], linker: str, guest: bytes | None = None,
                native_c: dict[str, bytes] | None = None, *, extra: tuple[bytes, bytes] | None = None,
                tests: bool = False) -> Path | None:
    """Compare normal builds or relink kernel self-tests with the checked guest objects."""
    if units.keys() != KERNEL_ASM.keys():
        raise ValueError("incomplete guest assembly")
    if tests and (guest is not None or extra is not None):
        raise ValueError("test kernels require an independent link")
    if ((guest is not None or tests) != (native_c is not None) or
            (native_c is not None and native_c.keys() != KERNEL_C.keys())):
        raise ValueError("inconsistent guest kernel C input set")
    output = build / "bin" / "scene-kernel-rebuilt.elf"
    with tempfile.TemporaryDirectory(dir=build) as temp:
        work = Path(temp)
        objects = []
        for path, unit in kernel_inputs(build, tests=tests):
            source = path.with_suffix("")
            # Test sources such as tests/slab.c and tests/timer_queue.c
            # intentionally share basenames with the code under test.
            if tests and (source.parent.name == "tests" or source.name.endswith("_test.asm")):
                objects.append(path)
                continue
            if native_c is not None and unit is not None:
                target = work / KERNEL_C[unit][1]
                target.write_bytes(native_c[unit])
            elif source.suffix == ".c":
                objects.append(path)
                continue
            else:
                target = work / (source.stem + ".o")
                target.write_bytes(units[source.stem])
            objects.append(target)
        if extra is not None:
            if guest is None or len(objects) > 126:
                raise ValueError("invalid kernel input boundary test")
            table, empty = extra
            check_callbacks(table)
            target = work / "table.o"
            target.write_bytes(table)
            objects.append(target)
            # Even an empty object can affect the alignment of the last
            # section. Use the full input sequence for the reference link.
            target = work / "extra.o"
            target.write_bytes(empty)
            objects.extend([target] * (128 - len(objects)))
        # The native linker preserves mergeable strings and constants in
        # input order. Disable LLD constant folding only for this comparison.
        options = [] if guest is None else ["-O0"]
        comparison = work / "reference.elf"
        subprocess.run([linker, *options, "-static", "--build-id=none", "-z", "max-page-size=0x1000",
                        "-T", str(ROOT.parent / "kernel/linker/x86_64.ld"),
                        *map(str, objects), "-o", str(comparison)], check=True, timeout=30)
        rebuilt = comparison.read_bytes()
    if tests:
        kernel_segments(rebuilt)
        output = build / "bin" / "scene-kernel-native-test.elf"
        output.write_bytes(rebuilt)
        print(f"LLD test kernel includes {len(KERNEL_C)} guest C and {len(units)} guest assembly objects")
        return output
    if guest is None:
        reference = (build / "bin" / "scene-kernel.elf").read_bytes()
        if kernel_segments(rebuilt) != kernel_segments(reference):
            raise ValueError("kernel entry, load segments or contents changed with guest assembly")
        print(f"All {len(units)} guest assembly objects linked, kernel entry and four load segments identical")
        print(f"Guest-assembled kernel SHA-256 {sha256(rebuilt).hexdigest()}")
        output.write_bytes(rebuilt)
        return output
    # Compare every output byte. A stripped guest image has no section
    # table. Remove only the host's section directory fields and trailer.
    entry, segments = kernel_segments(rebuilt)
    if kernel_segments(guest) != (entry, segments):
        raise ValueError("guest kernel entry, load segments or contents differ from LLD -O0")
    last, data = segments[-1]
    expected = bytearray(rebuilt[:last[2] + len(data)])
    expected[40:48] = bytes(8)
    expected[58:64] = bytes(6)
    if guest != expected:
        raise ValueError("unexpected guest kernel header, padding or trailer")
    if extra is not None:
        print("128 kernel objects from response files and direct paths match LLD -O0")
        return None
    output = build / "bin" / "scene-kernel-native.elf"
    output.write_bytes(guest)
    print(f"Guest-linked kernel matches LLD -O0, {len(guest)} bytes SHA-256 {sha256(guest).hexdigest()}")
    return output


def verify(path: Path, linker: str) -> tuple[dict[str, bytes], dict[str, bytes]]:
    files = data_disk.read_volume(path)
    expected = {"OUT": b"guest\n", "NEW.C": b'int main(void){puts("guest");return 7;}\n',
                "PACKAGES": b"", "STATS": b"1 3 16\n", "COUNT": b"2 3 10\n",
                "CHECK.SH": b"cd /data\npwd\necho test | upper\nexit\necho unreachable\n"}
    verify_objects(files, expected)
    verify_assembly(files, expected, path.parent / "bin")
    programs = verify_static(files, STATIC_INPUTS)
    for name in STATIC_INPUTS:
        expected[name.upper() + ".ELF"] = programs["bin/" + name]
    expected["ALT.SPK"] = files["SH.SPK"]
    products = [("multi", 1, ["MULTI"]), ("self", 1, ["ONE", "TWO", "LINKED"]), ("primes", 1, ["SEED", "PRIME"]),
                ("hello", 2, ["NEW"]), ("layout", 1, ["LAYOUT"])]
    products.extend((name, 1, [name.upper()]) for name in COMMANDS)
    for name, release, outputs in products:
        saved = f"PACKAGES/{name.upper()}"
        image = files.get(outputs[0] + ".SPK", b"")[224:]
        data = package.pack(name, release, image, bindings={"scene-c@1": "system"})
        entry, phoff = struct.unpack_from("<QQ", image, 24)
        ph = [struct.unpack_from("<IIQQQQQQ", image, phoff + i * 56) for i in range(7)]
        tls = {"multi": 24, "layout": 8}.get(name, 0)
        if (struct.unpack_from("<H", image, 56)[0] != (8 if tls else 7)
                or (tls and struct.unpack_from("<II6Q", image, phoff + 7 * 56) !=
                    (7, 4, len(image), len(image), len(image), 0, tls, 8))
                or tuple(h[0] for h in ph) != (3, 1, 1, 1, 2, 0x6474e552, 0x6474e551)
                or [h[1] for h in ph[1:4]] != [4, 5, 6] or ph[6][1] != 6
                or not ph[2][3] <= entry < ph[2][3] + ph[2][5]
                or ph[3][3] != ph[5][3] or ph[5][6] != 4096
                or image[512:526] != b"/bin/ld-scene\0"):
            raise ValueError(f"invalid native PIE layout for {name}")
        if name in ("multi", "layout"):
            if name == "multi":
                # The packaged link reverses the static input order. Align the second section to eight bytes.
                writable = USER_DATA["SECOND.O"].ljust(16, b"\0") + USER_DATA["FIRST.O"]
            else:
                # The sparse state and the table both require 16-byte alignment.
                writable = (struct.pack("<BxH4xQ", 1, 511, 0xfedcba9876543210) +
                            struct.pack("<2xBB2xBB8x", 9, 4, 31, 17) +
                            struct.pack("<I4xQQQQ24x", 2, 0, 256, 512, 1 << 41) +
                            struct.pack("<4i3sxi", 7, 10, 1, 0, b"ok\0", 3))
                # zero_area rounds up to 24 bytes, followed by saved()'s static record.
                if ph[3][6] != 8192 + 24 + 56:
                    raise ValueError("bad aligned BSS for layout")
            if (ph[3][5] != 8192 or ph[3][2] != ph[5][2] or
                    image[ph[3][2] + 4096:] != writable.ljust(4096, b"\0")):
                raise ValueError(f"bad writable data after RELRO for {name}")
        for key in outputs:
            expected[key + ".SPK"] = data
        expected[saved] = b""
        expected[saved + "/00000001.SPK"] = data
        print(f"Guest package {name} {len(data)} bytes SHA-256 {sha256(data).hexdigest()}")
    if files != expected:
        raise ValueError("native build contents or package copies differ")
    verify_lld(files, path.resolve().parent / "bin", linker)
    return programs, {name: files[key] for name, key in KERNEL_ASM.items()}
