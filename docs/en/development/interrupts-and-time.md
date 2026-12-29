# Hardware interrupts and early time base

## Boot sequence

After installing the exception IDT, the architecture layer remaps the 8259A to
vectors 32–47 and masks every IRQ. Once the memory subsystem owns CR3, the
interrupt layer validates the Limine-provided ACPI RSDP, walks XSDT/RSDT,
checks the MADT checksum, and reads Local APIC, IOAPIC, and Interrupt Source
Override records. MMIO pages are mapped into dedicated SceneOS higher-half
addresses, keeping physical registers outside core code.

When Local APIC mode is available, initialization masks its local vector
entries and every IOAPIC redirection entry, installs a spurious vector, then
opens only the GSI carrying the PIT. A typical Q35 MADT overrides ISA IRQ0 to
GSI 2; SceneOS consumes the table instead of hard-coding that override. If
RSDP or MADT discovery fails, the 8259A compatibility path remains active.
Before enabling device IRQs, fallback globally disables any firmware-enabled
Local APIC through IA32_APIC_BASE so a masked LINT0 cannot block direct 8259A
delivery. `smoke --pic` forces this path. This is a BSP boot choice, not runtime
controller switching; see [Intel SDM Vol. 3A §12.4.3](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf).

## Firmware topology and routing

Following [ACPI 6.6 §5.2.12](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html#multiple-apic-description-table-madt),
walk types 0, 1, 2, 5 and 9 by length. Skip well-formed unknown records.
Accept up to 256 processors and 16 IOAPICs. APIC IDs and ACPI UIDs must each
be unique. Retain offline slots and start only enabled processors. A single
64-bit local address override is allowed. The resulting address must match
IA32_APIC_BASE. Check the BSP against CPUID and verify the local ID on each
processor. The parser reads x2APIC entries while the driver uses xAPIC mode.

Map one uncached page per IOAPIC and read the pin count from its version
register. Eight-bit IOREGSEL, a redirection base of 0x10 and two registers
per entry allow 1 through 120 pins. Reject overlapping or wrapping GSI
intervals. Gaps and arbitrary table order are valid. Resolve the override,
find the GSI interval and subtract its base to get the pin. Explicit overrides
take precedence over implicit identity mappings. Reject duplicate overrides,
reserved trigger or polarity encodings and missing required routes. On failure
before activation, undo temporary mappings and retain the PIC. HPET, ECAM
and PCI BARs exclude occupied controller pages.

`smoke --smp` cross-checks actual CPU identities. Synthetic tables exercise
two controllers, gaps, IRQ12 on GSI 36, IRQ0 on GSI 2, a 64-bit local
address and malformed records. Q35 here exposes one IOAPIC. Delivery
through two controllers still needs validation on a suitable platform.

## Interrupt entry

NASM emits entries for legacy IRQ0–15 at vectors 32–47, local timer vector 48,
and APIC spurious vector 255. The common entry saves general registers, aligns the C
call stack for the SysV ABI, invokes the dispatcher, restores state, and
returns with `iretq`. IRQ0 increments the 64-bit tick count before sending a
Local APIC or 8259A EOI according to the active controller.
With [worker preemption](kernel-threads.md) enabled, only periodic events from
the selected source charge time slices after EOI on Ring 0 or Ring 3 return.
Input IRQs publish events. Vectors 49 and 50 handle [IPIs](../api/cpu.md).

The core owns a fixed 16-entry legacy IRQ registry. Drivers attach a handler
through `scene_irq_attach()`, and registration becomes visible only after the
architecture route succeeds. Duplicate attachment, an out-of-range line, and
a mismatched detach fail. `scene_irq_detach()` masks the IOAPIC/PIC input before
clearing the handler.

Every ISA Interrupt Source Override in MADT is retained as per-line GSI and
flags instead of handling IRQ0 alone. PIT now attaches IRQ0 through the same
interface. The common interrupt dispatcher invokes the registered entry,
then sends EOI through the active controller. Shared IRQs are not supported,
and attach/detach are currently restricted to serial boot; concurrency and
dynamic vector allocation remain future work.

## PIT and watchdog

PIT channel 0 uses mode 2 rate generation (control byte `0x34`) at approximately
100 Hz. The boot
self-test enables interrupts and waits for three ticks. The wait loop also
uses a two-billion-TSC-cycle startup watchdog so broken routing cannot leave
QEMU waiting forever.

ACPI traversal is now shared rather than private to the APIC driver. It checks
RSDP, XSDT/RSDT, every target-table checksum, and firmware-provided length
bounds. Q35 exposes a 64-bit 100 MHz HPET; SceneOS maps its MMIO page, resets
and enables the main counter, and selects it as the preferred monotonic source.

The core clock waits for a PIT tick boundary and measures TSC frequency over
eight ticks. The HPET path uses this measurement for diagnostics; without a
suitable HPET, it supplies the TSC fallback frequency. A failed measurement
does not disable a working HPET. Initialization fails only when neither HPET
nor a measured fallback is available. `python tools/scenectl.py smoke
--tsc-clock` forces the fallback. The current default QEMU CPU does not
advertise invariant TSC, so the fallback does not promise accuracy across
CPUs, sleep, migration, or frequency-state changes.

The architecture layer uses `ECX * EBX / EAX` as defined by
[Intel SDM CPUID.15H](https://cdrdv2-public.intel.com/868137/325462-089-sdm-vol-1-2abcd-3abcd-4.pdf).
It requires a supported leaf, nonzero denominator/numerator, and an enumerated
crystal frequency. A 64-bit product avoids truncating the ratio first.
Missing data returns zero; no model-specific crystal guess or CPUID.16H
processor-base-frequency substitution is made.

Diagnostics retain the reported frequency, PIT measurement, and invariant
flag. Comparisons accept frequencies from 1 MHz through 10 GHz and use a
50,000 ppm (5%) tolerance relative to the reported value, checking the limit
before rounding the displayed ppm. Status is `unavailable`, `invalid frequency`,
`unmeasured`, `within tolerance`, or `mismatch`. Missing CPUID frequency data
does not block boot. Invalid reports or mismatches only warn; they never
override HPET priority or the measured fallback frequency. One short sample
and the invariant flag do not prove cross-CPU synchronization, migration
safety, or long-term hardware accuracy.

Both sources use the same quotient-and-remainder nanosecond conversion instead
of directly multiplying `elapsed * 1,000,000,000`. The clock origin is source
initialization, not boot or the Unix epoch. Longer-window clock accuracy
checks remain future work.

## Monotonic time across processors

A shared HPET needs no per-CPU adjustment. With TSC fallback the BSP starts
16 rounds of sampling after AP startup and before parallel thread dispatch.
Following [Intel's RDTSC ordering guidance](https://intel.github.io/SDM/instruction/RDTSC.html),
LFENCE brackets the counter read. The BSP reads its counter before publishing
the request and after receiving the AP's sample. Each AP keeps the shortest
round trip. A sample inside the BSP window retains zero correction. Otherwise
the adjustment is the midpoint minus the AP sample. Hardware counters stay intact.

Reading the TSC with local interrupts masked pairs the sample with the right
CPU. Apply its signed adjustment, clamp pre-origin readings to zero and saturate
nanosecond overflow at UINT64_MAX. Atomic compare-and-exchange maintains one
nanosecond floor for both sources. The clock may plateau after a backward jump.
Startup sampling cannot rule out [drift or sleep effects](https://docs.kernel.org/virt/kvm/x86/timekeeping.html).

`smoke --smp --cpus 8 --tsc-clock` checks each CPU snapshot and passes a timestamp
around the CPUs for 16 rounds, requiring ordered reads and forward progress.
Omit `--tsc-clock` for shared HPET. `--clock-check` covers both correction signs,
minimum-window selection, early samples, regressions and saturation.

## Optional BSP Local APIC timer

`scene/local_timer.h` provides a hardware-interrupt event counter separate from
the monotonic clock and software timer queue. It is off by default.
`--lapic-scheduler` selects it for ordinary dispatch. `smoke --lapic-timer`
adds a separate test and releases the hardware afterward.
Dedicated vector 48 uses the common save/return path. The
dispatcher updates local-timer state and sends Local APIC EOI. It consumes no
legacy IRQ0–15 slot and invokes no arbitrary callbacks inside the IRQ.

The implementation uses the xAPIC 32-bit down-counter with a fixed divide by
16. Calibration waits for a PIT boundary, then counts with the timer interrupt
masked over 2–16 PIT ticks (eight in the self-test). When available, raw HPET
counts measure elapsed time; otherwise PIT ticks and frequency supply the
reference. The reported frequency is the divided counter rate, not the bus or
CPU frequency. Waits retain a bounded watchdog. Counter expiration, no
decrement, an invalid reference interval, and arithmetic overflow all fail.

One-shot delays round upward to a count; periodic rates use the nearest nonzero
reload value. Start writes initial count last; stop masks the LVT and writes
initial count zero, following [Intel SDM Vol. 3A §12.5.4](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf).
Stop cannot retract an interrupt already in IRR/ISR. Stopped state ignores
such an event, but the dispatcher still sends EOI. Rearm checks IRR, ISR, and
LVT delivery status and fails while an old event remains; callers may retry
after allowing interrupts to drain. Starting an active timer also fails
without replacing it. Configuration and snapshots save/restore the caller's
IF state instead of unconditionally enabling interrupts.

### Scheduling and wakeup

Before preemption starts, the BSP can reserve the local timer. Its periodic
rate follows the PIT setting. Vector 48 charges slices after EOI. IRQ0 keeps
counting compatibility ticks and acts as a watchdog without double charging.
After 40 ms without periodic progress and no pending interrupt, IRQ0 stops
the local counter and takes over scheduling on that interrupt. PIC mode and
calibration failure retain PIT dispatch.

With IF clear, idle takes the earliest finite deadline among blocked workers
and queued timers. If representable in 32 bits it programs a one-shot wake.
Any wake, including early device or PIT delivery, restores periodic operation
and rechecks monotonic time. If an old interrupt prevents rearm, its EOI
triggers a retry. Callbacks execute only in ordinary context. The compatibility
PIT remains active and still wakes the CPU periodically.

`--lapic-timer` temporarily masks IRQ0 and checks local preemption of a busy
worker and separate callback and waiter wakeups. It then restores IRQ0, stops
the counter and verifies PIT takeover during busy work. The ARAT diagnostic
uses CPUID.06H:EAX bit 2 per [Intel SDM Volume 3](https://cdrdv2-public.intel.com/671200/325462-sdm-vol-1-2abcd-3abcd.pdf#page=3404).
HLT and a simulated stall in QEMU cannot verify hardware deep C-states,
frequency changes or cross-CPU accuracy. These checks and TSC-deadline remain open.

## Software timer queue

The queue starts with 32 static slots. When full it adds a segment the size
of the entire previous capacity. Each segment holds stable records and a
separate min-heap of pointers spanning all segments. Swaps update pointers
and reverse indices. The low 20 ID bits locate a slot. The high 44 bits are a
queue-wide insertion serial. Exhaustion rejects new requests. Ordering by
nanosecond deadline and ID gives logarithmic heap adjustment for insertion,
cancellation and removal. Worker wait deadlines occupy no slots here.

BSP heap mutations mask interrupts. Allocation runs after restoring IF, then
the caller rechecks capacity and demand to handle growth, cancellation or
reclamation by a preempting worker. Only empty trailing segments detach, with
release after restoring IF. A single ordinary context invokes callbacks
outside the critical section. The [idle loop](kernel-threads.md) checks the
heap root and dispatches at most 32 items per pass.

`--thread-idle` checks IF-clear capacity, growth rollback at a conflicting
mapping, replacement from a callback, stale IDs, 1,025 mixed and tied deadlines,
two preempted producers and recovery of heap space, page tables and frames.

The boot self-test uses a common monotonic origin for 5 ms and 10 ms deadlines
and cancels a 7.5 ms item. `--clock-check` waits three PIT ticks between the
10 ms insertion and the earlier item, covering a host pause between insertions.
It then verifies order, cancellation, and an empty queue. PIT IRQs provide a
bounded wait window, but expiration uses only the selected monotonic clock and
does not assume that a number of IRQs equals exact wall-clock time.

## Automated validation

```powershell
python tools/scenectl.py smoke
python tools/scenectl.py smoke --page-fault
python tools/scenectl.py smoke --clock-check --timeout 10
python tools/scenectl.py smoke --clock-check --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --timeout 10
python tools/scenectl.py smoke --lapic-timer --tsc-clock --timeout 10
python tools/scenectl.py smoke --lapic-timer --pic --timeout 10
```

The default test requires `Interrupt controller: Local APIC + IOAPIC`, the PIT
GSI, IRQ lifecycle verification, one registered handler, the 100 Hz frequency,
at least three hardware ticks, `Clock source: HPET`, and timer
ordering/cancellation verification. `smoke --tsc-clock` requires
`Clock source: calibrated TSC`. The page-fault test requires the default steps
too, proving that exception and IRQ/time paths coexist.

All modes except the early exception test also require TSC diagnostic fields.
`--clock-check` adds a separate test translation unit covering missing leaves,
zero fields, fractional ratios, wide products, both tolerance boundaries,
missing measurements, and unsupported frequency ranges. Success emits
`Clock diagnostic edge cases: verified`. The current default QEMU CPU exposes
no usable CPUID.15H frequency, so its actual status is `unavailable`. Synthetic
cases validate decoding and classification, not a physical CPU's frequency.

Local-timer checks cover arithmetic boundaries, uninitialized/invalid/repeated
requests, periodic delivery followed by stop, exactly one one-shot delivery,
and rearm after draining an old interrupt. The drain test deliberately clears
IF until an interrupt is pending, verifies immediate rearm after stop fails,
then restores IF and checks that the old event is ignored and rearm succeeds.
It also checks continuing PIT ticks and an unchanged IRQ registration count.
`--tsc-clock` disables the HPET path, selecting PIT calibration. `--pic` requires
an unavailable local timer with a working PIT. `--pic --keyboard` and
`--pic --mouse` cover master-PIC and cascaded slave-PIC input routes. Any
`[PANIC]` makes smoke fail.

When HPET is available, the test also measures the rate of eight PIT ticks
against it and requires 75%–125% of the configured rate. This broad tolerance
catches errors such as doubled delivery; it is not an accuracy certification.
The old control byte `0x36` actually selected mode 3. This host's QEMU IOAPIC
path showed roughly doubled ticks, making PIT calibration about half the HPET
result. The intended mode 2 and this regression check now address that case.
