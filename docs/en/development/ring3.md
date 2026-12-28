# x86-64 Ring 3 test

Run these commands from the SceneOS root. The test uses headless QEMU and serial logs.

```powershell
python tools/scenectl.py smoke --ring3 --timeout 15
python tools/scenectl.py smoke --preset release --ring3 --pic --tsc-clock --timeout 15
```

Success includes `Ring 3 round trip: verified` followed by
`BSP idle interrupt wakeup: verified`. An ordinary `build` or `smoke` turns
`SCENEOS_RING3_SELF_TEST` off. Focused modes are mutually exclusive.

## Execution

1. The test uses the regular GDT user data and code segments. Bootstrap
   temporarily installs a DPL 3 interrupt gate for `int 0x80`.
   [Process system calls](../api/process.md) use a separate `int 0x81` gate.
2. The kernel copies built-in position-independent code to a staging page.
   After unmapping it, the same frame is mapped read-only and executable in
   the lower half. Each of two workers gets a writable, non-executable user
   stack page with unmapped guards. Worker kernel stacks retain supervisor
   permissions. See the [paging API](../api/paging.md).
3. Each worker enters via `iretq` using fixed selectors and flags, passing
   its ID and clearing the other general registers. The original kernel call
   chain is abandoned. Entry checks include worker ID, user CS/SS, IF, IOPL,
   stack bounds and a frame immediately below the worker's TSS RSP0.
4. The first software interrupt returns a known value. User code polls the
   gate until a real PIT interrupt occurs in user mode. The PIT path records
   delivery and preserves a register canary. Four fault checks follow.
   The kernel selects a fixed return address and stack for thread exit.
5. Bootstrap reaps both workers and drops the test mappings. The second round
   must leave the warmed free page count unchanged. First-use intermediate
   tables remain allocated. Bootstrap removes the gate and resumes normal idle.

The frame layout and fault codes follow chapters 7 and 9 of the
[Intel system programming manual, volume 3A](https://cdrdv2-public.intel.com/835754/253668-sdm-vol-3a.pdf).
Each worker must receive vector 14 in the following order.

| User operation | Error code | CR2 target |
| --- | --- | --- |
| Write read-only code | 7 | User code page base |
| Read a dedicated supervisor page | 5 | Test page base |
| Read the lower stack guard | 4 | Current user RSP minus 4096 |
| Execute on the NX user stack | 21 | Current user RSP minus 8 |

The order, faulting instruction, CR2 and error code must match before returning
to a fixed continuation. Unexpected faults still halt the kernel. Four workers
across two rounds must complete all 16 checks.

## Limits

Only built-in instructions run. Both workers run sequentially on the same CR3.
This probe excludes private processes, external loading, user preemption and
regular system calls. Do not run untrusted code here. Ordinary builds omit the
user payload, DPL 3 test gate and user fault recovery path.
