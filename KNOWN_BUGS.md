# Known bugs

## Scheduler

### SCH-001 — Period counter overflow can replenish a budget early

**Status** — Confirmed, deferred

Each thread's 32-bit `period_cnt` wraps after 2³² ticks, about 497 days at
the kernel's default 100 Hz or 49.7 days at the stress suite's 1000 Hz.
Both `scheduler_handle_tick()` and `scheduler_check_wait_queue()` in
[scheduler.c](src/scheduler.c) treat zero as a period boundary. When the
period doesn't divide 2³² evenly, a worker can receive CPU time too soon.

**Reproduce** from the repository root

```sh
make -C tests stress CASES=rollover
```

The [rollover test](src/tests/scheduler_stress.c) starts the counter near
its limit. A worker with a one-tick budget and a five-tick period runs
again on the second tick, when idle should run.

### SCH-002 — Exit stress test expects a zombie after idle has run

**Status** — Confirmed outdated assertion, test update pending

The [exit test](src/tests/scheduler_stress.c) expects exactly one zombie
when the lower-priority worker resumes. While that worker waits for its
next period, [the idle thread](src/scheduler.c) reclaims the exited
worker. An instrumented QEMU run confirmed that at tick 10 the stage
was 3, the zombie queue was empty, the exited TCB was `UNUSED`, and
only idle and the lower-priority worker remained. Allocated page count
returned to the level measured before creating the higher-priority worker.

**Reproduce** from the repository root

```sh
make -C tests stress CASES=exit
```

At tick 10, the assertion `stage == 3 && scheduler.zombie_queue_size == 1` fails.

### SCH-004 — Thread stack overflow can corrupt allocator metadata

**Status** — Risk identified, no overflow observed

Each [thread stack](src/include/tcb.h) has 3,580 bytes after reserving
space for the allocation header and FPU state. Thread calls and interrupt
handlers share that space. The stack grows down toward the allocation
header without a guard, so an overflow can overwrite it before the kernel
detects a problem.

**Suggested check** — Add a canary at the low end of the stack and check
it during context switches under deep calls and PIT preemption.

## Keyboard

### BLD-003 — Kernel link omits the circular queue

Reproduced with `make -B -C src casos`. [sources.mk](src/sources.mk)
omits `circular_queue.c`, leaving three queue functions undefined.

### KBD-003 — Boot leaves the keyboard queue uninitialized

Confirmed by inspection. [Boot](src/init.c) unmasks IRQ1 without calling
`keyboard_init()`. The zero-capacity queue rejects every press. The driver
also discards the allocation result. Check initialization before enabling IRQ1.

### KBD-004 — Reading a key can overwrite three adjacent bytes

Confirmed by inspection. [keyboard_read_key](src/keyboard_driver.c) casts
a character pointer to a 32-bit pointer. A successful dequeue writes four
bytes. Dequeue into a local 32-bit value and copy one byte to the caller.

### KBD-005 — IRQ1 can interrupt a queue size update

Identified by inspection. [Enqueue and dequeue](src/circular_queue.c)
both modify the shared count. An interrupted decrement can lose an
increment. Protect the consumer's dequeue on this single-core kernel.

## Resolved

### BLD-002 — Live scheduler tests failed to link after keyboard integration

[The test build](tests/Makefile) links a [test-only keyboard handler](src/tests/keyboard_stub.c)
that traps if IRQ1 arrives. These suites unmask only IRQ0.
Verified with `make -B -C tests pit threads stress`. All three linked and
ran in QEMU. PIT passed 4/4, RMS passed 3/3, and stress passed 20/22
with the existing SCH-001 and SCH-002 failures.

### KBD-002 — Releases and empty reads had no defined return value

[`get_char()`](src/keyboard_driver.c) now returns zero for releases and
empty reads, and the handler skips zero. The per-interrupt debug print
is disabled. QEMU key taps A, B and C produced exactly `abc` without
extra characters. The empty-read path was verified by inspection.

### KBD-001 — Keyboard debug output treated key presses as raw text

The driver now translates presses through `kbd_US`. QEMU confirmed that
pressing A prints `a`. Release handling is tracked in KBD-002.

### IRQ-003 — Keyboard interrupts could not reach the handler

[IDT setup](src/int.c) now installs vector 33 before IRQ1 is unmasked,
resolving the reported general protection fault (error 266). QEMU
delivered all six press and release events for A, B and C.

### BLD-001 — Keyboard handler missing from kernel link

[sources.mk](src/sources.mk) now includes the driver. Verified with
`make -B -C src casos`.

### IRQ-001 — Timer interrupts fell through to the unhandled IRQ branch

Verified by inspection that [irq_handler](src/int.c) now uses mutually
exclusive branches for vectors 32 and 33.

### IRQ-002 — Keyboard interrupts lacked PIC acknowledgement

Verified by inspection that [irq_handler](src/int.c) now sends
`pic_send_eoi(1)` after the keyboard handler. Repeated interrupts verified in QEMU with IRQ-003.

Recheck SCH-005 through SCH-007 with `make -C tests stress CASES="x87 alignment reap"`.

### SCH-003 — Idle could starve a worker with a very long period

**Status** — Fixed and verified in QEMU

[`thread_create()`](src/thread.c) now rejects worker periods at or above
[`IDLE_PRIO`](src/include/scheduler.h) before allocating a frame. This
keeps idle below every worker in scheduling priority.

A temporary QEMU test confirmed that `IDLE_PRIO` and `UINT32_MAX` were
rejected without changing page, TCB, or run queue counts. A worker with
period `IDLE_PRIO - 1` was accepted and placed ahead of idle. The existing
`reject` stress test also passed.

### SCH-005 — Context switches could lose floating-point state

**Status** — Fixed and verified in QEMU

[Context switch assembly](src/asm/cxt_switch.S) now saves and restores
each thread's FPU state with `fxsave` and `fxrstor`. The first dispatch
only restores the incoming state. The `x87` stress test passed with two
workers using different rounding modes across 74 observed switches.

### SCH-006 — New threads started with a misaligned stack

**Status** — Fixed and verified in QEMU

[`scheduler_init_stack()`](src/scheduler.c) now uses the thread ID as
one word of padding in the initial stack frame. The `alignment` stress
test confirmed that the call-site stack pointer was 16-byte aligned.

### SCH-007 — The last exited thread could retain its frame and TCB

**Status** — Fixed and verified in QEMU

[Idle](src/scheduler.c) now reclaims zombies even when no other thread
exits. The `reap` stress test confirmed that the zombie queue emptied,
only idle's TCB remained, and page usage returned to baseline. SCH-002
tracks the separate test that still expects the zombie to remain.

### SCH-008 — Removing the heap root could remove the wrong worker

**Status** — Fixed and verified in QEMU

A higher-priority insertion can move the running worker away from the
heap root. [The scheduler](src/scheduler.c) now removes that worker by
index on exit or budget expiration and processes wakeups afterward.
Both [regression cases](src/tests/scheduler_cases.c) passed in
`make -C tests scheduler` — exit after a higher-priority insertion
and simultaneous wakeup and expiration.
