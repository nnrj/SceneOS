"""Drive the ordinary user shell over COM1, without a guest test build."""

from contextlib import ExitStack
from pathlib import Path
import socket
import subprocess
import time
from typing import BinaryIO

if __package__:
    from . import gpu_check, qemu_monitor, toolchain_check
else:
    import gpu_check, qemu_monitor, toolchain_check


def verify(command: list[str], serial_log: Path, timeout: int, net: str | None = None,
           kernel_command: str | None = None, gpu_loss: bool = False) -> None:
    # Redirected QEMU stdio on Windows consumes CR and can drop burst input.
    # A loopback socket preserves octets and supplies UART backpressure.
    with ExitStack() as stack, socket.socket() as endpoint:
        endpoint.bind(("127.0.0.1", 0))
        endpoint.listen(1)
        endpoint.settimeout(min(10, timeout))
        command = [*command, "-serial", f"tcp:127.0.0.1:{endpoint.getsockname()[1]}"]
        forward = 0
        if net:
            # Expose only this disposable VM's one-shot test listener to
            # the loopback interface. The user backend remains restricted.
            with socket.socket() as reservation:
                reservation.bind(("127.0.0.1", 0))
                forward = reservation.getsockname()[1]
            command[command.index("-netdev") + 1] += f",hostfwd=tcp:127.0.0.1:{forward}-:8033"
        deadline = time.monotonic() + timeout
        fault = stack.enter_context(gpu_check.listen(command)) if gpu_loss else None
        with subprocess.Popen(command, stdin=subprocess.PIPE if fault else subprocess.DEVNULL,
                              stdout=subprocess.PIPE if fault else None, text=True) as guest:
            try:
                channel, _ = endpoint.accept()
                endpoint.close()
                with channel, serial_log.open("wb", buffering=0) as log:
                    def disconnect():
                        monitor = qemu_monitor.Monitor(guest, deadline)
                        gpu_check.reset(monitor, fault, disconnect=True)
                        monitor.hmp("sendkey a 30")

                    exercise(channel, log, deadline, net, forward, kernel_command, disconnect if fault else None)
            finally:
                guest.kill()
                guest.wait(timeout=5)
    print("COM1 shell editing, pipelines, EOF, respawn and UTF-8 disk paths verified")


def exercise(channel: socket.socket, log: BinaryIO, deadline: float, net: str | None, forward: int,
             kernel_command: str | None = None, disconnect=None) -> None:
    pending = bytearray()

    def until(marker: bytes) -> bytes:
        while marker not in pending:
            try:
                channel.settimeout(max(0.001, deadline - time.monotonic()))
                chunk = channel.recv(4096)
            except TimeoutError:
                raise ValueError(f"COM1 waiting for {marker!r}, tail {pending[-120:]!r}") from None
            if not chunk or time.monotonic() > deadline:
                raise ValueError(f"COM1 stopped before {marker!r}, tail {pending[-120:]!r}")
            log.write(chunk)
            pending.extend(chunk)
            if b"[PANIC]" in pending or b"[EXCEPTION]" in pending:
                raise ValueError("kernel fault on COM1")
        end = pending.index(marker) + len(marker)
        seen = bytes(pending[:end])
        del pending[:end]
        return seen

    send = channel.sendall

    def check(data: str | bytes, result: str, prompt: str = "/") -> None:
        send(data.encode() if isinstance(data, str) else data)
        reply = until((prompt + " $ ").encode())
        # Require the command's output on its own line, never just the echo.
        if result and ("\r\n" + result + "\r\n").encode() not in reply:
            raise ValueError(f"COM1 missing {result!r}, tail {reply[-140:]!r}")
        if not result and (b"sh: " in reply or b"cannot " in reply):
            raise ValueError(f"COM1 unexpected error: {reply[-140:]!r}")

    welcome = b""
    if disconnect:
        welcome = until(b"Desktop ready")
        disconnect()
    welcome += until(b"SceneOS serial console") + until(b"/ $ ")
    # Account for asynchronous boot notices before draining the first command.
    for notice in (b"aid scene.ai/1 ready", b"netd DHCP lease acquired" if net else b""):
        if notice and notice not in welcome:
            welcome += until(notice)
    prefix = '{"protocol":"scene.ai/1","request_id":"cli","ok":'
    check("ai calc '6*7'\r", prefix + 'true,"result":{"value":"42"}}')
    check("ai ask '帮忙计算一下' '3*9'\r", prefix + 'true,"result":{"value":"27"}}')
    check("ai suggest '删除文件'\r", prefix + 'false,"error":"unknown_intent"}')
    if net:
        card = "virtio-net" if net == "virtio" else "e1000"
        check("net info\r", card + " up  52:54:00:12:34:56")
        check("ai net\r", prefix + 'true,"result":{"link":true,"configured":true}}')
        check("net info | upper\r", "IPV4 10.0.2.15  MASK 255.255.255.0")
        send(b"echo SceneOS-response | net serve 8033 | upper > /data/stream.txt\r")
        until(b"Waiting for one TCP connection")
        with socket.create_connection(("127.0.0.1", forward), timeout=5) as client:
            client.sendall(b"request from loopback\n")
            client.shutdown(socket.SHUT_WR)
            response = bytearray()
            while True:
                data = client.recv(256)
                if not data:
                    break
                response.extend(data)
                if len(response) > 256 or time.monotonic() >= deadline:
                    raise ValueError("TCP response overrun")
            if response != b"SceneOS-response\n":
                raise ValueError(f"TCP response mismatch: {response!r}")
        until(b"/ $ ")
        check("cat /data/stream.txt\r", "REQUEST FROM LOOPBACK")
        check("rm /data/stream.txt\r", "")
        print("COM1 loopback TCP request, response and half-close verified")
    else:
        check("net info\r", "Network unavailable")
        check("ai net\r", prefix + 'false,"error":"unavailable"}')
    check("echo serial | upper\r\n", "SERIAL")
    check("echo | wc\r", "1 0 1")
    check("echo '' left '' 'right side' ''\r", " left  right side ")
    # Cover an exact fit, a flush before the next separator and an empty
    # argument after a full buffer. Verify the bytes as well as the count.
    check("echo " + "z" * 1023 + " | wc\r", "1 1 1024")
    check("echo " + "a" * 1022 + " b\r", "a" * 1022 + " b")
    check("echo " + "a" * 1023 + " '' end\r", "a" * 1023 + "  end")
    check("abi 51\r", "implemented")
    check("abi 52\r", "implemented")
    check("abi 53\r", "implemented")
    check("abi 54\r", "implemented")
    check("abi 55\r", "implemented")
    if kernel_command is not None:
        check("multi\r", "two files")
        check("multi | upper\r", "TWO FILES")
        check("sh -e < /share/sdk/kernel.sh\r", "Linked SceneOS kernel ELF")
        check("sh -e < /share/variants.sh\r", "Compiled relocatable ELF")
        check("cc -c /share/sdk/src/kernel/spans.c /data/spans.o -ffreestanding\r", "Compiled relocatable ELF")
        check("cc -o /data/spans.spk spans 1 /data/spans.o /data/ranges.o "
              "/data/mem.o /data/memory.o /data/utf8.o /data/frame.o /data/acpi.o\r", "Compiled native package")
        check("pkg install /data/spans.spk\r", "spans 1")
        check("pkg run spans\r", "Kernel ranges, memory, UTF-8, framebuffer and ACPI verified")
        check("cc -c /share/sdk/src/kernel/routes.c /data/routes.o -ffreestanding\r", "Compiled relocatable ELF")
        check("cc -o /data/routes.spk routes 1 /data/routes.o /data/madt.o /data/irqcore.o "
              "/data/mem.o /data/memory.o\r", "Compiled native package")
        check("pkg install /data/routes.spk\r", "routes 1")
        check("pkg run routes\r", "MADT routes, IRQ callbacks and interrupt state verified")
        check("cc -c /share/sdk/src/kernel/devices.c /data/devices.o -ffreestanding\r", "Compiled relocatable ELF")
        check("cc -o /data/devices.spk devices 1 /data/devices.o /share/peer.o /data/keys.o "
              "/data/ps2key.o /data/ps2ptr.o /share/pool.o\r", "Compiled native package")
        check("pkg install /data/devices.spk\r", "devices 1")
        check("pkg run devices\r", "Clang struct arguments and returns, key state, PS/2 keyboard and pointer verified")
        check("cc -c /share/sdk/src/kernel/timing.c /data/timing.o -ffreestanding\r", "Compiled relocatable ELF")
        check("cc -o /data/timing.spk timing 1 /data/timing.o /data/tsc.o\r", "Compiled native package")
        check("pkg install /data/timing.spk\r", "timing 1")
        check("pkg run timing\r", "CPUID, TSC, stack rows, clock arithmetic, bit scans and 8/16/32/64-bit atomics verified")

        def reject(line: str, reason: str, location: str = "") -> None:
            send((line + "\r").encode())
            response = until(b"/ $ ")
            if not any(part.startswith(b"cc " + location.encode()) and part.endswith(b"  " + reason.encode())
                       for part in response.splitlines()):
                raise ValueError(f"COM1 missing kernel diagnostic {reason!r}, tail {response[-140:]!r}")

        reject("cc -o /data/bad.spk devices 1 /data/devices.o /share/badpool.o", "invalid object constants")
        reject("cc -c /share/sdk/src/kernel/escape.c /data/bad.elf -ffreestanding", "invalid include path")
        reject("cc -c /share/sdk/src/kernel/parent.c /data/bad.elf", "invalid include path")
        reject("cc -c /share/sdk/src/kernel/parent.c /data/bad.elf -ffreestanding -D 1BAD",
               "invalid command-line macro")
        reject("cc -c /share/sdk/src/kernel/parent.c /data/bad.elf -ffreestanding -D A=B",
               "invalid command-line macro")
        check("cc -c /share/sdk/src/kernel/parent.c /data/parent.o -ffreestanding -D ONE\r",
              "Compiled relocatable ELF")
        flags = "cc -c /share/sdk/src/kernel/parent.c /data/bad.elf -ffreestanding -D ONE"
        reject(flags + " -D TWO=2", "invalid command-line macro")
        reject(flags + " -D ONE", "target macro already defined")
        reject(flags + " -E TWO", "expected -D")
        reject(flags + " -D __x86_64__", "target macro already defined")
        invalid = (
            ('__attribute__((used)) static int x=3;', "expected section attribute"),
            ('__attribute__((aligned(8))) static int x=3;', "unsupported or duplicate attribute"),
            ('__attribute__((used,used,section(".data.x"))) static int x=3;', "unsupported or duplicate attribute"),
            ('__attribute__((section(".data.x"),section(".data.y"))) static int x=0;', "unsupported or duplicate attribute"),
            ('__attribute__((section(42))) static int x=0;', "expected section name"),
            ('__attribute__((section(".data.x\\0bad"))) static int x=0;', "invalid section name"),
            ('__attribute__((section(".data.x/y"))) static int x=0;', "invalid section name"),
            ('__attribute__((section(".text"))) static int x=0;', "unsupported writable section"),
            ('__attribute__((section(".data"))) static int x=0;', "unsupported writable section"),
            ('__attribute__((section(".data.x"))) int x=0;', "expected static section object"),
            ('__attribute__((section(".data.x"))) static void x(void){}', "expected static section object"),
            ('__attribute__((section(".data.x"))) static _Thread_local int x;', "expected static section object"),
            ('__attribute__((section(".data.x"))) static volatile const int x=0;', "expected writable section initializer"),
            ('__attribute__((section(".data.x"))) static int x;', "expected writable section initializer"),
            ('int a; __attribute__((section(".data.x"))) static int *x=&a;', "named section address initializer"),
            ('__attribute__((section(".data.x"))) static char x=1; long a[16384]={1};', "initialized data too large"),
            ('long a[16384]={1}; __attribute__((section(".data.x"))) static int x=1;', "initialized data too large"),
            ('typedef int (*cb)(int); cb f; void g(void){__atomic_exchange_n(&f,0,0);}', "invalid callback atomic operation"),
            ('typedef int (*cb)(int); cb f; void g(void){__atomic_store_n(&f,g,3);}', "incompatible callback"),
            ('typedef int (*cb)(int); cb f; void g(void){__atomic_store_n(&f,1,3);}', "incompatible callback"),
            ('typedef int (*cb)(int); cb f; void g(void){__atomic_store_n(&f,0,2);}', "invalid store order"),
            ('typedef int (*cb)(int); cb f; void g(void){__atomic_load_n(&f,3);}', "invalid load order"),
            ('#if defined(__x86_64__)\n#else\n#elif defined(A)\n#endif', "elif after else"),
            ("int f(void){goto missing;}", "undefined label"),
            ("void f(void){done:;{done:;}}", "duplicate label"),
            ("void f(void){done:;}void g(void){goto done;}", "undefined label"),
            ("int f(void){goto 42;}", "expected identifier"),
            ("int f(void){goto return;}", "expected identifier"),
            ("void f(void){goto a a:;}", "unexpected token or missing delimiter"),
            ("void f(void){int goto;}", "expected identifier"),
            ("int f(void){ return puts(0); }", "undeclared function"),
            ("enum a { X, X };", "duplicate enumerator"),
            ("enum a { X=2147483647, Y };", "enum value out of range"),
            ("enum a { X }; int X;", "conflicting enumerator"),
            ("enum a { X }; struct a;", "conflicting tag"),
            ("struct a { int x; }; union a;", "conflicting tag"),
            ("union a { int x; int y[]; };", "invalid flexible array"),
            ("union a { int x; long y; }; union a u={1,2};", "too many struct initializers"),
            ("struct s{int n; int x[];};union u{struct s a;int y;};union u v[2];", "array of flexible records"),
            ("struct a{int x;union{int y;long x;};};", "duplicate or excessive member"),
            ("struct a{int x;};struct b{int x;};void f(struct a a,struct b b){a=1?a:b;}",
             "incompatible conditional records"),
            ("struct a{int x;};void f(struct a a){a=0?1:a;}", "incompatible conditional records"),
            ("enum a v;", "unknown enum"),
            ("int f(enum a { X } x);", "invalid enum definition"),
            ("long f(void){ return 0x10000000000000000UL; }", "integer overflow"),
            ("long f(void){ return 18446744073709551616U; }", "integer overflow"),
            ("long f(void){ return 1UUL; }", "invalid integer suffix"),
            ("struct __attribute__((aligned)) a { int b; };", "unsupported struct attribute"),
            ("struct __attribute__((packed)) a;", "packed attribute requires definition"),
            ("enum a { X = 1U << 32 };", "invalid bound shift"),
            ("enum a { X = 1U << 31 };", "array bound out of range"),
            ('#include "../sdk.h"', "invalid include path"),
            ('#include "/boot.h"', "invalid include path"),
            ('#include "reject.c"', "include depth limit"),
            ("struct a { int x[]; };", "invalid flexible array"),
            ("struct a { int x; char a[]; char b; };", "flexible array must be last"),
            ("struct a { int x; char a[]; }; struct a arr[1];", "array of flexible records"),
            ("struct a { int x; char a[]; }; struct b { struct a sub; };", "nested flexible array"),
            ("struct a { int x; char a[]; }; int f(struct a *p){return sizeof(p->a);}", "sizeof flexible array"),
            ("struct a { int x; char a[]; }; void f(void){struct a x={1,2};}", "cannot initialize flexible array"),
            ("struct a { _Alignas(3) char x; };", "invalid member alignment"),
            ("struct a { _Alignas(2) int x; };", "weakened member alignment"),
            ('_Alignas(32) char x[1];', "invalid object alignment"),
            ('static _Alignas(6) int x;', "invalid object alignment"),
            ('_Alignas(4) long x=1;', "weakened object alignment"),
            ('_Alignas(16) int f(void);', "aligned function"),
            ('_Alignas(16) extern int x;', "expected aligned object definition"),
            ('long n=offsetof(struct a, x);', "offsetof requires complete struct"),
            ('struct a{int x;};long n=offsetof(struct a, y);', "unknown offsetof member"),
            ('struct a{int x[2];};long n=offsetof(struct a, x.y);', "expected nested record"),
            ('int a[2]={[2]=1};', "too many array initializers"),
            ('int a[1][2][3];', "at most two array dimensions"),
            ('int a[2][0];', "invalid array bound"),
            ('long a[2][2000000];', "array row too large"),
            ('void f(void){int a[2][3]={{1,2,3,4}};}', "too many array initializers"),
            ('int f(int a[][2]);int f(int a[][3]);', "parameter mismatch"),
            ('int f(int a[][2]);int f(int (*p)[3]);', "parameter mismatch"),
            ('int (*p)[0];', "invalid array bound"),
            ('int (*p)[2][3];', "at most two array dimensions"),
            ('void f(void){int a[2][2];int (*p)[3]=a;}', "incompatible array row"),
            ('void f(int (*a)[2]);void g(int *a){f(a);}', "incompatible array row"),
            ('void f(int a[][2]);void g(void){int a[2][3];f(a);}', "incompatible array row"),
            ('void f(int a[][2],int b[][3]){a=b;}', "incompatible array row"),
            ('int a[]={[8388608]=1};', "array index out of range"),
            ('int a[]={[2]=};', "missing initializer"),
            ('void f(void){static const uint8_t a[1]={[1]=4};}', "too many array initializers"),
            ("struct a { int x; }; void f(void){struct a a={1,2};}", "too many struct initializers"),
            ("struct a { int x; }; void f(void){struct a a={.y=2};}", "unknown initializer member"),
            ("struct a { int x; }; void f(void){struct a a; a=3;}", "incompatible struct assignment"),
            ("void f(void){switch(1){case 1: case 1: break;}}", "duplicate case"),
            ("void f(void){switch(1){default: default: break;}}", "duplicate default"),
            ("void f(int *p){switch(p){break;}}", "switch requires integer"),
            ("void f(int v){switch(v){case 1: continue;}}", "continue outside loop"),
            ("typedef int (*cb)(int); int f(cb g){return g();}", "missing argument"),
            ("typedef int (*cb)(int); int f(cb g){return g(1,2);}", "extra argument"),
            ("typedef int (*cb)(int); int g(void); void f(void){cb x=g;}", "incompatible callback"),
            ("typedef int (*cb)(int); void f(cb g){g++;}", "invalid callback arithmetic"),
            ("typedef int (*cb)(int); int g(void); const cb a=g;", "incompatible callback"),
            ("typedef int (*cb)(int); const cb a=unknown;", "expected declared function"),
            ("typedef int (*cb)(int); int g; const cb a=&g;", "expected declared function"),
            ("typedef int (*cb)(void); int g(void); cb a=g;", "expected freestanding read-only callback"),
            ("typedef int (*cb)(void); static int g(void); const cb a=g;", "undefined static symbol"),
            ("struct __attribute__((packed)) t{char x;int (*f)(void);};int g(void);const struct t a={1,g};",
             "unaligned callback initializer"),
            ('int f(void){int v[];return 0;}', "missing array initializer"),
            ('int f(void){int v[]={};return 0;}', "empty inferred array"),
            ('void f(void){int v[]={1,,2};}', "missing initializer"),
            ('void f(void){static int v[3];static int v;}', "duplicate or excessive local"),
            ('void f(int n){static int v=n;}', "expected integer initializer"),
            ('void f(void){static int v[]={};}', "empty inferred array"),
            ('void f(void){static long a[1572865];}', "global storage too large"),
            ('void f(void){static long a[16385]={1};}', "initialized data too large"),
            ('struct a;void f(void){static struct a x;}', "incomplete type"),
            ('int x;void f(void){int x;static int *p=&x;}', "expected static object address"),
            ('int f(void){{static int x;}return x;}', "unknown variable"),
            ('void f(void){__asm__ volatile ("int3" : : : "memory");}', "unexpected token or missing delimiter"),
            ('void f(void){static const uint8_t s[]={256};}', "expected byte constant"),
            ('struct a{int x;}; struct a f(void){return 0;}', "incompatible struct assignment"),
            ('int f(int a,int b,int c,int d,int e,int f,int g,int h,int i,int j,int k,int l,int m);',
             "at most twelve parameters"),
            ('typedef int (*cb)(int,int,int,int,int,int,int,int,int,int,int,int,int);', "at most twelve parameters"),
            ('void f(void){__asm__ volatile ("unknown");}', "unsupported inline assembly"),
            ('void f(void){__asm__ volatile ("pause" : : : "cc");}', "unsupported asm clobber"),
            ('void f(int x){__asm__ volatile ("inb %1, %0" : "=a"(x) : "Nd"(12));}', "expected byte output"),
            ('void f(void){__asm__ volatile ("outb %0, %1" : : "a"(1), "r"(2));}', "expected port constraint"),
            ('void f(int x){__asm__ volatile ("inw %1, %0":"=a"(x):"Nd"(2));}', "expected 16-bit output"),
            ('void f(short x){__asm__ volatile ("inl %1, %0":"=a"(x):"Nd"(2));}', "expected 32-bit output"),
            ('void f(int x){__asm__ volatile ("outw %0, %1"::"a"(x),"Nd"(2));}', "expected 16-bit input"),
            ('void f(long x){__asm__ volatile ("outl %0, %1"::"a"(x),"Nd"(2));}', "expected 32-bit input"),
            ('void f(int x){__asm__ volatile ("outl %0, %1"::"a"(x),"Nd"(2):"cc");}', "unsupported asm clobber"),
            ('void f(void){static const char s[2]="abc";}', "string initializer too long"),
            ('char s[2]="a" "bc";', "string initializer too long"),
            ('static const char s[2]="a" "bc";', "string initializer too long"),
            ('void f(void){char s[2]="ab" "c";}', "string initializer too long"),
            ('struct s{char a[2];};struct s v={.a="xyz"};', "string initializer too long"),
            ('void f(void){char a[2][2]={"x","abc"};}', "string initializer too long"),
            ('void f(void){enum { X=1, X=2 };}', "duplicate enumerator"),
            ('void f(int n){enum { n=2 };}', "duplicate enumerator"),
            ('void f(void){enum { X=2147483647, Y };}', "enum value out of range"),
            ('void f(void){enum { X=2 };_Static_assert(X==3,"wrong");}', "static assertion failed"),
            ('int f(void){{enum { X=1 };}return X;}', "unknown variable"),
            ('enum {X=4};void f(int X){_Static_assert(X==4,"hidden");}', "expected integer initializer"),
            ('int f(void){enum {X=2}; X=1; return X;}', "assignment requires an object"),
            ('void f(int x){__asm__ volatile ("cpuid" : "=b"(x));}', "expected 32-bit output constraint"),
            ('void f(long x){__asm__ volatile ("cpuid":"+a"(x));}', "expected 32-bit output"),
            ('void f(long x){__asm__ volatile ("rdmsr":"=a"(x));}', "expected 32-bit output"),
            ('void f(long x){__asm__ volatile ("wrmsr"::"c"(x));}', "expected 32-bit input"),
            ('void f(int x){__asm__ volatile ("wrmsr"::"c"(x),"a"(x),"d"(x):"cc");}', "expected memory clobber"),
            ('void f(long x){__asm__ volatile ("lfence; rdtsc; lfence" : "=a"(x));}', "expected 32-bit output"),
            ('void f(int x){__asm__ volatile ("mov %%cr3, %0":"=r"(x));}', "expected 64-bit output"),
            ('void f(int x){__asm__ volatile ("mov %%cr0, %0":"=r"(x));}', "expected 64-bit output"),
            ('void f(int x){__asm__ volatile ("mov %%cr2, %0":"=r"(x));}', "expected 64-bit output"),
            ('void f(int x){__asm__ volatile ("pushfq; popq %0":"=r"(x)::"memory");}', "expected 64-bit output"),
            ('void f(long x){__asm__ volatile ("pushfq; popq %0; cli":"=r"(x)::"cc");}', "expected memory clobber"),
            ('void f(void){__asm__ volatile ("sti" ::: "cc");}', "expected memory clobber"),
            ('void f(void){__asm__ volatile ("cli" ::: "cc");}', "expected memory clobber"),
            ('#include <stdint.h>\nint x=UINT16_C(12U);', "invalid integer macro"),
            ('#include <stdint.h>\nint x=UINT8_C(3 + 4);', "invalid integer macro"),
            ('void f(long x){__asm__ volatile ("mov %%cr4, %0":"=d"(x));}', "expected register output"),
            ('void f(long x){__asm__ volatile ("mov %0, %%cr0; mov %1, %%cr4; fninit; fxrstor64 (%2)"'
             '::"r"(x),"r"(x),"r"(x):"memory");}', "expected FX byte pointer"),
            ('void f(long x,char *p){__asm__ volatile ("mov %0, %%cr0; mov %1, %%cr4; fninit; fxrstor64 (%2)"'
             '::"r"(x),"r"(x),"r"(p):"cc");}', "expected memory clobber"),
            ('void f(long x){__asm__ volatile ("mov %%cr3, %0":"=a"(x));}', "expected register output"),
            ('void f(int x){__asm__ volatile ("mov %0, %%cr3"::"r"(x):"memory");}', "expected 64-bit input"),
            ('void f(long x){__asm__ volatile ("invlpg (%0)"::"r"(x):"cc");}', "expected memory clobber"),
            ('void f(long x){__asm__ volatile ("mov %0, %%cr3"::"a"(x):"memory");}', "expected register input"),
            ('#if defined(A) | defined(B)', "extra conditional tokens"),
            ('#if defined(A) && 1', "identifier expected in directive"),
            ('#if !defined(A) || defined(B', "missing closing parenthesis"),
            ('#include "../local.h"', "invalid include path"),
            ('void f(void *p){__atomic_load_n(p,0);}', "expected integer or boolean atomic pointer"),
            ('void f(void){__atomic_thread_fence(6);}', "invalid memory order"),
            ('void f(int n){__atomic_thread_fence(n);}', "invalid memory order"),
            ('void f(short *p){__atomic_load_n(p,4);}', "invalid load order"),
            ('void f(uint8_t *p){__atomic_store_n(p,1,1);}', "invalid store order"),
            ('void f(short *p,char *q){__atomic_compare_exchange_n(p,q,0,0,0,0);}', "atomic expected type mismatch"),
            ('struct x{int y;}; struct x a[2]={0,1};', "expected struct initializer list"),
            ('void f(void){int a[2][2]={0,1};}', "unexpected token or missing delimiter"),
            ('void f(_Bool *p){__atomic_fetch_or(p,1,0);}', "invalid boolean atomic operation"),
            ('void f(_Bool *p){__atomic_compare_exchange_n(p,p,1,0,0,0);}', "invalid boolean atomic operation"),
            ('void f(_Bool *p){__atomic_exchange_n(p,1,6);}', "invalid memory order"),
            ('void f(void){__asm__ volatile("sfence" ::: "cc");}', "expected memory clobber"),
            ('void f(int *p){__builtin_clz(p);}', "expected integer for bit scan"),
            ('static _Noreturn int x;', "expected _Noreturn function"),
            ('static const int x[]={};', "empty inferred array"),
            ('static int x[];', "missing array initializer"),
            ('void f(int n){static const int a[]={n};}', "expected integer initializer"),
            ('void f(void){static const int a[1]={1,2};}', "too many array initializers"),
            ('void f(long *p){__atomic_load_n(p,3);}', "invalid load order"),
            ('void f(int *p){__atomic_store_n(p,1,2);}', "invalid store order"),
            ('void f(int *p){__atomic_load_n(p,6);}', "invalid memory order"),
            ('void f(int *p,long *q){__atomic_compare_exchange_n(p,q,1,0,0,0);}', "atomic expected type mismatch"),
            ('void f(int *p){__atomic_compare_exchange_n(p,p,1,0,0,2);}', "invalid compare failure order"),
            ('void f(int *p){__atomic_compare_exchange_n(p,p,1,0,3,1);}', "invalid compare failure order"),
            ('void f(int *p){__atomic_fetch_add(p,1,8);}', "invalid memory order"),
            ('void f(int *p){__builtin_ctzll(p);}', "expected integer for bit scan"),
            ('_Static_assert(4 > 2 && 1 == 2,"no");', "static assertion failed"),
            ('int x=1/(2-2);', "zero divisor in constant"),
            ('int x=1U<<32;', "invalid constant shift"),
            ('long x=1UL>>-1;', "invalid constant shift"),
            ('int x=2147483647+1;', "constant overflow"),
            ('long x=-9223372036854775807L-2;', "constant overflow"),
            ('int x=50000*50000;', "constant overflow"),
            ('long x=(-9223372036854775807L-1)/-1;', "constant overflow"),
            ('int x=1<<31;', "constant overflow"),
            ('int x=(void)1;', "expected integer cast"),
            ('int x=(int *)0;', "expected integer cast"),
            ('struct a{int n;}; int x=(struct a)1;', "expected integer cast"),
            ('int x=(uint8_t)1 << 31;', "constant overflow"),
            ('int x=-(int32_t)0x80000000U;', "constant overflow"),
            ('int x=(uint32_t)(2147483647 + 1);', "constant overflow"),
            ('int x=1/(uint8_t)256;', "zero divisor in constant"),
            ('long x=1U << (int8_t)255;', "invalid constant shift"),
            ('_Static_assert(_Alignof(struct incomplete) == 8,"no");', "incomplete type"),
            ('#define BAD(x,x) x', "duplicate macro parameter"),
            ('#define BAD(x y) x', "expected macro delimiter"),
            ('#define BAD(x,y,) x', "identifier expected in directive"),
            ('#define BAD(a,b,c,d,e,f,g,h,i,j,k,l,m) a', "too many macro parameters"),
            ('#define SUB(x,y) ((x)-(y))\nint n=SUB(1);', "missing macro argument"),
            ('#define SUB(x,y) ((x)-(y))\nint n=SUB(,2);', "missing macro argument"),
            ('#define SUB(x,y) ((x)-(y))\nint n=SUB(1, );', "missing macro argument"),
            ('#define SUB(x,y) ((x)-(y))\nint n=SUB(1,2,3);', "extra macro argument"),
            ('#include <scene/slab.h>\nint x=SCENE_SLAB_CACHE();', "missing macro argument"),
            ('#include <scene/slab.h>\nint x=SCENE_SLAB_CACHE(int,int);', "extra macro argument"),
            ('#include <scene/slab.h>\nint x=SCENE_SLAB_CACHE(int;', "unterminated macro argument"),
            ('#elif defined(A)', "unmatched conditional"),
            ('int x=018;', "invalid octal digit"),
            ('_Thread_local int x=7;', "initialized TLS unsupported"),
            ('int x[1]={1,2};', "too many array initializers"),
            ('int *x=1;', "expected static object address"),
            ('long x; int *p=&x;', "incompatible object address"),
            ('int *p=&missing;', "expected non-TLS object"),
            ('int x[2]; int *p=&x;', "expected non-TLS object"),
            ('int x(void); int *p=&x;', "expected non-TLS object"),
            ('_Thread_local int x; int *p=&x;', "expected non-TLS object"),
            ('struct __attribute__((packed)) t{char c;int *p;};int x;struct t v={1,&x};',
             "unaligned address initializer"),
            ('int x=1lL;', "invalid integer suffix"),
            ('int x=1ULl;', "invalid integer suffix"),
            ('int x=1LLUu;', "invalid integer suffix"),
            ('int x=1LLL;', "invalid integer suffix"),
            ('long x=9223372036854775808ll;', "integer overflow"),
            ('void f(void){static const int x[];}', "missing array initializer"),
            ('void f(void){static const uint64_t x[16385];}', "literal pool full"),
            ('struct s{int x;}; struct s v=4;', "expected struct initializer list"),
            ('struct s{int x;}; struct s v[1]={{1},{2}};', "too many array initializers"),
            ('struct s{int x;}; struct s v[2]={{.y=2}};', "unknown initializer member"),
            ('long a[16385]={1};', "initialized data too large"),
            ('struct s{int n; int a[];}; struct s x={1};', "initialized flexible struct"),
            ('struct s{int n; int a[];}; int f(struct s x);', "flexible struct parameter"),
            ('struct s{int x;}; int f(struct s x); int g(void){return f(0);}', "incompatible struct argument"),
            ('struct s{long a[4097];}; void f(struct s x);', "argument area too large"),
            ('int x; int y=x;', "expected integer initializer"),
            ('struct a{int x;};void f(void){struct a v={.x.a=2};}', "expected nested record"),
            ('struct a{int x;};void f(void){struct a v={.x 1};}', "unexpected token or missing delimiter"),
        )
        check("echo '__attribute__((section(\".data.x\"))) static int x=1;' > /data/place.c\r", "")
        reject("cc -c /data/place.c /data/bad.elf", "section requires freestanding C")
        for i in range(17):
            check(f"echo '__attribute__((section(\".data.x{i}\"))) static int x{i}={i};' "
                  f"{'>>' if i else '>'} /data/place.c\r", "")
            if i == 15:
                check("cc -c /data/place.c /data/place.o -ffreestanding\r", "Compiled relocatable ELF")
        reject("cc -c /data/place.c /data/bad.elf -ffreestanding", "too many named sections")
        for source, reason in invalid:
            for i, line in enumerate(source.splitlines()):
                check(f"echo '{line}' {'>>' if i else '>'} /data/reject.c\r", "")
            reject("cc -c /data/reject.c /data/bad.elf -ffreestanding", reason)
        print(f"Checked boot, ACPI, interrupts, input, timing and {len(invalid)} freestanding diagnostics")
        check("echo 'int f(void){' > /data/jump.c\r", "")
        check("echo 'goto absent;' >> /data/jump.c\r", "")
        check("echo 'return 0;}' >> /data/jump.c\r", "")
        reject("cc -c /data/jump.c /data/bad.elf", "undefined label", "/data/jump.c:2 ")
        check("cc /share/demo/entry.c /data/demo.spk demo 1\r", "Compiled native package")
        check("pkg install /data/demo.spk\r", "demo 1")
        check("pkg run demo\r", "nested source verified")
        reject("cc /share/demo/err.c /data/bad.spk demo 1", "unknown variable", "/share/demo/sub/error.h:2 ")
        reject("cc -c /share/demo/splice.c /data/bad.o -ffreestanding", "unknown variable", "/share/demo/splice.c:2 ")
        check("cc /share/demo/cont.c /data/exact.spk exact 1\r", "Compiled native package")
        check("pkg install /data/exact.spk\r", "exact 1")
        check("pkg run exact\r", "exact arrays verified")
        check("echo 'int private_api(void);' > /data/local.h\r", "")
        check("echo '#include \"local.h\"' > /data/local.c\r", "")
        check("echo 'int main(void){return private_api();}' >> /data/local.c\r", "")
        reject("cc /data/local.c /data/bad.spk demo 1", "undefined function")
        for path in ("../local.h", "./local.h", "a/../local.h", "a//local.h", "a/", "/data/local.h"):
            check(f"echo '#include \"{path}\"' > /data/local.c\r", "")
            reject("cc -c /data/local.c /data/bad.elf", "invalid include path")
        check("echo '#include \"demo/sub/first.h\"' > /data/local.c\r", "")
        reject("cc -c /data/local.c /data/bad.elf", "cannot open source or header")
        print("Verified relative includes, file diagnostics and private header isolation")
        check("echo 'int x; int *p=&x;' > /data/address.c\r", "")
        reject("cc -c /data/address.c /data/bad.elf", "expected static object address")
        check("echo 'int x; int *p[3]={[1]=&x,[1]=0};' > /data/address.c\r", "")
        check("cc -c /data/address.c /data/address.o -ffreestanding\r", "Compiled relocatable ELF")
        bad = kernel_command.replace("/data/kernel.elf", "/data/bad.elf")
        check("echo 'extern int unused;' > /data/empty.c\r", "")
        check("cc -c /data/empty.c /data/empty.o -ffreestanding\r", "Compiled relocatable ELF")
        check("cc -c /share/sdk/src/kernel/callbacks.c /data/table.o -ffreestanding\r",
              "Compiled relocatable ELF")
        check(kernel_command.replace("/data/kernel.elf", "/data/check.elf") + " @/share/extra.rsp\r",
              "Linked SceneOS kernel ELF")
        archive = kernel_command.replace("/data/desc.o /data/context.o", "/share/gates.a")
        check(archive.replace("/data/kernel.elf", "/data/ar.elf") + "\r", "Linked SceneOS kernel ELF")
        reject(bad + " @/share/member.rsp", "invalid kernel member")
        reject("cc -kernel /data/bad.elf @/share/many.rsp", "too many kernel inputs")
        reject("cc -kernel /data/bad.elf @/share/empty", "empty kernel list")
        check("echo '@/share/sdk/kernel.rsp' > /data/list.rsp\r", "")
        reject("cc -kernel /data/bad.elf @/data/list.rsp", "invalid kernel path")
        check("echo > /data/list.rsp\r", "")
        reject("cc -kernel /data/bad.elf @/data/list.rsp", "invalid kernel path")
        for case in ("zero", "long", "cr"):
            reject(f"cc -kernel /data/bad.elf @/share/{case}.rsp", "invalid kernel path")
        print("Rejected 8 malformed or excessive kernel input lists")
        reject("cc -kernel /data/bad.elf /share/short.a", "truncated kernel archive")
        reject("cc -kernel /data/bad.elf /data/memory.o", "missing kernel entry")
        reject(bad + " /data/desc.o", "duplicate kernel symbol")
        reject(bad.replace(" /data/desc.o", ""), "undefined kernel symbol")
        for name, reason in (("type", "unsupported kernel relocation"),
                             ("index", "invalid kernel relocation"),
                             ("span", "invalid kernel relocation"),
                             ("overlap", "invalid kernel relocation"),
                             ("range", "kernel relocation outside section"),
                             ("overflow", "kernel relocation overflow"),
                             ("writable", "unsupported kernel section")):
            reject(bad.replace("/data/except.o", f"/share/{name}.o"), reason)
        check("echo keep > /data/hold.elf\r", "")
        reject(bad.replace("/data/bad.elf", "/data/hold.elf"), "output exists or cannot be published")
        check("cat /data/hold.elf\r", "keep")
        print("Rejected 12 invalid or conflicting kernel links")
        check("sh -e < /share/sdk/user.sh\r", "Linked static ELF")
        check("sh -e < /share/utests.sh\r", "Linked static ELF")
        invalid_list = "mkinit invalid file list or replacement"
        for i in range(15):
            check(f"mkinit /data/bad.cpi /share/reject{i}.lst\r", invalid_list)
        tiny = "mkinit /data/bad.cpi /share/tiny.lst"
        check(tiny + " share/unknown /data/hold.elf\r", invalid_list)
        check(tiny + " share/new /data/hold.elf share/new /bin/init\r", invalid_list)
        check(tiny + " bin/init /data/hold.elf\r", "mkinit invalid input or archive too large")
        check(tiny + "\r", "mkinit invalid input or archive too large")
        check("mkinit /data/hold.elf\r", "mkinit output unavailable")
        check("mkinit /data/tiny.cpi /share/tiny.lst share/new /data/hold.elf\r",
              "Created newc boot archive")
        print("Rejected 20 bad newc lists, input files or conflicting outputs")
        for i in range(len(toolchain_check.invalid_maps())):
            check(tiny + f" @/share/reject{i}.map\r", invalid_list)
        check(tiny + " @/share/tiny.map bin/init /bin/init\r", "usage  mkinit OUTPUT [LIST [NAME FILE] ...] or "
              "mkinit OUTPUT LIST @MAP")
        check("echo keep > '/data/新 文件'\r", "")
        check("mkinit /data/mapped.cpi /share/tiny.lst @/share/tiny.map\r", "Created newc boot archive")
        check("mkinit /data/max.cpi /share/max.lst @/share/max.map\r", "Created newc boot archive")
        check("mkinit /data/full.cpi /share/full.lst\r", "Created newc boot archive")
        check("mkinit /data/boot.cpi /share/sdk/boot.list @/share/sdk/user.map\r", "Created newc boot archive")
    else:
        check("cc -c /share/sdk/src/string.c /data/string.o\r", "Compiled relocatable ELF")
    check("cc -c /share/sdk/src/echo.c /data/greet.o\r", "Compiled relocatable ELF")
    check("cc -o /data/greet.spk greet 1 /data/string.o /data/greet.o\r", "Compiled native package")
    check("pkg install /data/greet.spk\r", "greet 1")
    check("pkg run greet linked | upper\r", "LINKED")
    check("cc /share/primes.c /data/primes.spk primes 1\r", "Compiled native package")
    check("pkg install /data/primes.spk\r", "primes 1")
    check("pkg run primes 10 | wc\r", "4 4 8")
    check("calc (1.5+2)*3\n", "10.5")
    check("pkg install /share/units1.spk\r", "units 1")
    check("pkg run units 1 mi km | cat\r", "1.609344")
    check("pkg install /share/units2.spk\r", "units 2")
    check("pkg run units 68 f c\r", "20")
    check("pkg rollback units\r", "units 1")
    check("pkg run units 10 ft m\r", "3.048")
    check("lspci\r", "0000:00:00.0 8086:29c0 060000 Host bridge")
    check("cpu 0 cpu\r", "Allowed 0")
    check("exit\x15echo 删除\x08\x7fkept\r", "kept")
    check("exit\x03", "")
    check("mkdir '/data/急救 目录'\r", "")
    folder = "/data/急救 目录"
    check("cd '/data/急救 目录'\r", "", folder)
    check("echo on-disk > résumé.txt\r", "", folder)
    check("cat RÉSUMÉ.TXT | upper\r", "ON-DISK", folder)
    check("cd /\n", "")
    check("pwd\r", "/")
    check("mkdir '/data/测试 目录'\r", "")
    check("echo Test > /data/p.txt\r", "")
    check("cp /data/p.txt '/data/测试 目录'\r", "")
    check("cp /data/p.txt '/data/测试 目录'\r", "cp  /data/测试 目录/p.txt  already exists")
    check("ls '/data/测试 目录'\r", "P.TXT")
    check("mv '/data/测试 目录/p.txt' /data/q.txt\r", "")
    check("cat /data/q.txt | upper\r", "TEST")
    check("wc < /data/q.txt\r", "1 1 5")
    check("play /data/q.txt\r", "play  expected 16-bit PCM WAV, mono or stereo, 8000-96000 Hz")
    check("rm /data/p.txt /data/q.txt\r", "")
    check("rmdir '/data/测试 目录'\r", "")
    check("cat /data/p.txt\r", "cat: no such file /data/p.txt")
    check("ls '/data/测试 目录'\r", "ls: cannot list directory")
    check("sleep 0.04\r", "")
    send(b"cat | upper\r")
    until(b"cat | upper\r\n")
    send(b"read from stdin\r")
    until(b"\r\nREAD FROM STDIN\r\n")
    send(b"\x04")
    until(b"/ $ ")
    check("exit\x00echo bad\r", "sh: input line discarded")
    check(b"exit\xff\r", "sh: input line discarded")
    check(b"exit\xe4\xb8\r", "sh: input line discarded")
    check("echo replacement-\ufffd\r", "replacement-\ufffd")
    check("echo limit".ljust(4095) + "\r", "limit")
    check("exit".ljust(4096) + "\r", "sh: input line discarded")
    send(b"sleep 0.8\r")
    until(b"sleep 0.8\r\n")
    send(b"x" * 9000 + b"exit\r")
    until(b"/ $ ")
    if until(b"/ $ ") != b"\r\nsh: input line discarded\r\n/ $ ":
        raise ValueError("COM1 ring overflow allowed a partial line through")
    check("exit\r", "Console shell exited")
    check("\x04", "Console shell exited")
    check("echo resumed | upper\n", "RESUMED")
