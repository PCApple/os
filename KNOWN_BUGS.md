# Known bugs

## Scheduler

### SCH-010 — Thread initialization clears memory before checking allocation

Open, confirmed by inspection. [thread_init](src/thread.c) calls memset
on tcb_array before checking for NULL. Force the first allocation to fail
as in init_handles_tcb_allocation_failure in src/tests/scheduler_cases.c.
This attempts a write at address zero, risking corruption or a fault.
Runtime impact unverified. The scheduler fixture also rejects allocations
over one page, so increasing the TCB size can expose this path.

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

### KBD-005 — IRQ1 can interrupt a queue size update

Identified by inspection. [Enqueue and dequeue](src/circular_queue.c)
both modify the shared count. An interrupted decrement can lose an
increment. Protect the consumer's dequeue on this single-core kernel.

### KBD-008 — Caps Lock suppresses Shift on symbols

A temporary QEMU case failed with Caps Lock on and Shift held while
pressing `1` and `/`. The Caps Lock branch returns `1/` instead of `!?`.

## Filesystem

### SH-003 — Shell path buffer handling

Partially fixed. src/programs/cd.c now clears shell.cwd before copying.
Both cd .. and cd ../home/../etc pass in `make -C tests commands`.
Run `make -C tests sanitize` to reproduce a stack-use-after-scope with
ls . in src/programs/ls.c. The inner new_path expires before fs_open.
src/programs/mkdir.c also ignores path normalization failure, risking
an invalid path on overflow (unverified).

### FS-001 — Shell directories disappear after reboot

Open pending reboot verification. The mkdir cache reset cases in
`make -C tests commands` pass on the simulated disk. In QEMU, run `mkdir persistx` and `ls`, then
restart with the same disk. [mkdir](src/programs/mkdir.c) can leave
directory changes in memory only.

### FS-002 — Filesystem flush hides disk write errors

Reopened after rollback. Force disk_write to fail on a dirty block.
[cache_flush_all](src/block_cache.c) retains the dirty block but does
not report the failure to [fs_flush](src/fs.c).

## Strings

### STR-001 — strcpy reads the destination before copying

Open by inspection. [strcpy](src/strings.c) limits the copy to the old
destination length. With a zeroed eight-byte destination and source
"child", it passes zero to strncpy. An uninitialized destination risks
an out-of-bounds read in strlen. Runtime verification pending.

## Resolved

### SH-005 — ls requires an optional argument

Resolved. src/programs/ls.c selects shell.cwd when argc is one.
Verified the no-argument listing in `make -B -C tests test`. The
relative path lifetime issue remains open under SH-003.

### SH-004 — cd accepts files

Resolved. src/programs/cd.c checks fs_is_a_file before opening the path.
Verified with `make -B -C tests test`. The regular file case rejects
/home/file and preserves /home as the working directory.

### BLD-011 — Command tests failed to link printk

Resolved. Link the real print.o in tests/Makefile so cd diagnostics use
the fixture terminal. Verified with make -C tests commands (24 passed,
four known command failures). Moved the cd diagnostic after successful
path resolution to avoid printing an uninitialized buffer on failure.

### BLD-010 — Conflicting command buffers

Resolved. Only mkdir.c still defines a global new_path. The duplicate
symbols in cd.c and ls.c are gone. Verified with `make -B -C src`.

### FS-003 — Reverse directory traversal omitted names

Retired with removal of fs_inode_to_path. The stale test reference
prevented linking fs_lookup. Moved seven path and buffer cases to
fs_build_full_path, which resolves strings without reverse inode lookup.
All 73 filesystem tests pass under `make -C tests test`.

### SCH-009 — ps leaves interrupts disabled

Resolved. In QEMU, running `ps` displayed a fresh prompt but ignored
`echo ok` because [scheduler_print_running_threads](src/scheduler.c)
left interrupts disabled. It now restores the saved flags and returns
zero. After rebuilding, two consecutive rounds of `ps` followed by
`echo ok` each printed the thread list, echoed ok and returned to the prompt.

### TERM-006 — VGA cursor stayed behind while typing

Resolved. Boot to the shell and type a character. Previously the hardware
cursor stayed at the firmware position. [terminal.c](src/terminal.c) now
enables the cursor and updates its position after output and clear.
QEMU register checks passed at the prompt, after typing, Backspace, Enter,
clear, wrapping, Backspace across a wrap, and scrolling.

### BLD-009 — Echo failed to compile

Resolved. `make -C src` stopped at a missing semicolon in
[echo.c](src/programs/echo.c). The corrected return statement compiled
and the kernel booted in QEMU.

### SH-002 — Boot reports success even if shell creation fails

Resolved by inspection. [shell_init](src/shell.c) now propagates thread
creation failure and [init](src/init.c) checks it before printing success.
Normal startup passed in QEMU. Failure injection pending.

### BLD-007 — Duplicate program_t definition

Resolved. Running `make -B -C src` compiled init.c with programs.h both
directly and through shell.h, redefining struct program. Added a header
guard to [programs.h](src/include/programs.h). A double-include syntax
check and the full rebuild passed.

### BLD-008 — Missing cd symbol during kernel link

Resolved. The same rebuild exposed an undefined reference to cd from
program_init. Added programs/cd.c to [sources.mk](src/sources.mk) and
verified that the full kernel linked.

### SH-001 — Shell thread creation fails with zero budget and period

Resolved. [shell_init](src/shell.c) now uses c=1 and t=5. QEMU displayed
the prompt and handled repeated lines of keyboard input.

### BLD-006 — Kernel link omitted shell_init

Resolved. Running `make -C src` failed with an undefined reference to
shell_init after startup began calling it. Added shell.c to
[sources.mk](src/sources.mk). The rebuilt kernel passed QEMU checks for
prompt display, editing, empty lines, input length, and scrolling.

### TERM-005 — A full input buffer splits a command

Resolved. [terminal_readline](src/terminal.c) now waits for Enter even
when full. A mock keyboard test with a four-byte buffer and abc followed
by Enter, d, Enter verified the second read returns d without a blank line.

### TERM-003 — Zero capacity underflows the input limit

Resolved. [terminal_readline](src/terminal.c) now rejects null buffers
and zero capacity before subtracting one. A mock keyboard test verified
both return zero without consuming input or modifying the zero-capacity buffer.

### TERM-004 — Backspace leaves a wrapped character visible

Resolved. [terminal_putchar](src/terminal.c) now moves back to the previous
row at column zero. A mock VGA and keyboard test starting at column 79
verified that A, Backspace, Enter returns an empty line and clears the cell.

### BLD-005 — Keyboard test guest lacks printk

Resolved. The [keyboard driver](src/keyboard_driver.c) now queues keys
without calling printk. This also removes the output dependency that
closed the keyboard_driver.h → print.h → terminal.h → keyboard_driver.h
cycle. Guards prevented infinite inclusion but exposed unrelated headers
to callers. All three headers compile independently, the kernel links,
and `make -B -C tests keyboard` passed 16/16 cases.

### TERM-001 — Backspace advances the output position

Resolved by inspection. For A followed by Backspace, the new branch in
[terminal_putchar](src/terminal.c) moves left and blanks the cell.
Runtime verification pending. Wrapped lines are covered by TERM-004.

### TERM-002 — terminal_init has no definition

Resolved. Removed the stale declaration from [terminal.h](src/include/terminal.h)
that would cause a link failure if called. The kernel builds with
terminal_initialize and the header now declares terminal_readline.

### KBD-009 — Keyboard queue allocation failure went unreported

[Boot](src/init.c) now checks for a negative initialization result. In
QEMU normal boot echoed `abc`. Forcing queue allocation to fail in a
temporary build printed `Keyboard driver failed` before IRQ1 was enabled.

### BLD-004 — Keyboard tests declared the old initialization return type

[The guest](src/tests/keyboard.c) now uses the driver header declaration.
A clean rebuild compiled successfully. BLD-005 tracks the separate link error.

### KBD-006 — Shift failed to reverse Caps Lock for letters

The driver now checks Shift inside the Caps Lock letter path.
`make -B -C tests keyboard` passed 16/16, including Shift+A producing
lowercase `a` with Caps Lock on.

### KBD-007 — Null destination consumed a pending key

[keyboard_read_key](src/keyboard_driver.c) now rejects NULL before dequeue.
The pending key was preserved in `make -B -C tests keyboard`.

### KBD-004 — Reading a key could write to an arbitrary address

[The driver](src/keyboard_driver.c) now passes `&output` to dequeue and
copies one byte to the caller. The one-byte guard test passed and all
16 cases completed in `make -B -C tests keyboard`.

### BLD-003 — Kernel link omitted the circular queue

[sources.mk](src/sources.mk) now includes `circular_queue.c`. Verified
with `make -B -C src casos`.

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
