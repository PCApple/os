My operating system

Run `./build.sh` from the repository root to build `casos` there.
Use `./build.sh --disassemble` to also generate disassembly in `src/dissasm/`.
If the boot image is mounted at `/mnt/casos`,
the script also copies the kernel into its boot directory. Run `./run.sh`
or `./run.sh normal` to boot QEMU using the disk images in `src/`.
Run `./run.sh kernel` to rebuild and boot the local kernel directly with the same disks, bypassing the boot image copy.
Run `./run.sh gdbgui` to start QEMU paused and open gdbgui with kernel
symbols. Use `continue` in GDB to boot. Stopping the gdbgui server stops QEMU.

Run `./clean.sh` to remove object files, dependency files, editor backups,
disassembly, and the built `casos` binary. Source files and disk images are kept.

Edit `src/sources.mk` to choose which files are built: list C files under
`C_SOURCES` and assembly `.S` files under `ASM_SOURCES`, with paths relative
to `src/`. Object files and disassembly are derived from those lists.
Changes to the lists trigger a relink, including when a source is removed.

For individual steps, use `make -C src casos` or `make -C src disassemble`.

## Tests

After boot tests, the kernel starts the scheduler with IRQ0 at 100 Hz
(10 ms per tick). The kernel and live RMS and PIT tests share
`SCHEDULER_TICK_HZ` in `src/include/pit.h`.

The kernel runs block-cache, filesystem, and scheduler tests on boot. Their
cases live under `src/tests/`, with a shared runner in `src/tests.c`. Use a
disposable writable ATA drive 1 for the disk-backed tests in QEMU.

Run `make -C tests keyboard` for the standalone QEMU keyboard suite.
It injects Set 1 bytes through the emulated keyboard controller and checks
IRQ1 delivery, translation, modifiers, read boundaries, and queue overflow.
The guest initializes its own keyboard queue, so it does not exercise the
normal boot sequence. It prints a final pass count and fails the target if
any case fails.

Run `make -C tests scheduler` to run just the scheduler suite headlessly in
QEMU without disk images. It uses the same cases as the boot suite. Cases in
`src/tests/scheduler_cases.c` cover the ready heap, RMS admission, budget
and period updates, task slot reuse, context switches, and allocation failures.
The fixture masks hardware interrupts so cases can drive ticks deterministically
and enter the real IRQ0 assembly stub with a software interrupt. The target
prints each result and exits nonzero on a failed case, guest crash, or timeout.
The regressions for existing scheduler bugs fail until those bugs are fixed.

Run `make -C tests pit` for a separate diskless QEMU boot with a 100 Hz PIT.
Only IRQ0 is unmasked. Two CPU-bound workers enter through `scheduler_run()`
and exercise budget expiration, higher-priority wakeup, and resumption after
exit. A final hardware tick checks register preservation. The guest uses the
kernel allocator and interrupt handler. The runner times out after 15 seconds
if timer delivery or scheduling stalls.

Run `make -C tests stress` for the live scheduler stress suite, or select cases
with `make -C tests stress CASES="nonharmonic random3 switches"`. Each case
boots a fresh diskless QEMU guest with a 1,000 Hz PIT. QEMU instruction
counting accelerates guest time. The emulated PIT delivers IRQ0 through the
kernel IDT and interrupt handler. Each guest has a 60-second host timeout.
The runner continues after failures and returns nonzero if any case fails.

The observer in `src/tests/scheduler_stress.c` checks the heap, budgets,
queue membership, idle task and running state on each IRQ. Its switch count
tracks changes in TID between samples. A child can run and exit between
samples, so the lifecycle tests count child runs separately.

| Cases | What they check |
| --- | --- |
| `nonharmonic`, `ties`, `random1` through `random8` | Compare actual worker progress and remaining budgets against a linear RMS model. The first interrupt sets release zero. Periods 5, 7 and 11 run for two full cycles of 385 ticks. Equal priorities can run in either order. Each seeded case runs six workers for 1,024 intervals. |
| `unit`, `full`, `idle` | A worker with 1/1 or 7/7 utilization runs every interval. With no workers, only idle runs. |
| `switches` | Observe 100,000 TID changes while checking nested stack locals, general-purpose registers and EFLAGS across IRQs. The assembly probe waits with HLT until an interrupt arrives. |
| `lifecycle`, `capacity`, `reject` | Run 10,000 immediate exits, fill all available slots eight times, and reject 256 invalid or overloaded admissions. Compare page allocation and TCB counts after cleanup. |
| `exit`, `reap` | Check a high-priority exit while a lower-priority task waits. Separately, expect the final zombie to be reclaimed within 100 ticks without explicit cleanup. |
| `rollover` | Seed a period-five worker just before 32-bit wrap and check that rollover does not grant an early release. |
| `alignment`, `x87` | Probe 16-byte alignment at the worker call site and test whether two workers retain independent x87 rounding modes. These are explicit ABI and floating-point support checks. |

Run `./run.sh threads` to watch a diskless RMS scheduling test in QEMU, or
`make -C tests threads` to run it headlessly. Three CPU-bound workers are
created in order C, B, A. Their budgets and periods are 4/16, 2/8 and 1/4
ticks. The first PIT interrupt establishes release zero. At 100 Hz (10 ms per tick) the test
checks each completed interval against `ABBCACCCABB.A...` for three cycles.
A dot is idle. A preempts C at tick 4, and C resumes at tick 5.

Run `./run.sh thread-fs` to watch two filesystem workers in QEMU, or
`make -C tests thread-fs` to run the same test headlessly. Both commands build
a separate kernel and create temporary disks. The normal images are untouched.
With the PIT at 20 Hz, the odd and even workers get 5 and 6 ticks per 20-tick
period. Each creates 300 files. The test checks that both workers made progress
before either finished and verifies the directory contains all 600 names.
The interactive window stays open on the result until you close QEMU.

Run `make -C src test` for the filesystem lookup tests (host GCC on Linux,
no disk images or QEMU required). They exercise the real `fs.c` and `strings.c`
with an in-memory cache, checking exact results, sparse direct/indirect/double
indirect blocks, filename boundaries, parent traversal across inode blocks,
cache failures, balanced releases, and preservation of cached data. Cases run
sequentially in one process, resetting the fixture between cases. Assertion
failures continue to the next case; crashes stop the process. A cache-call limit
catches repeated lookup loops; there is no timeout.

Directory lookup returns an inode index, with `-1` for failure. Parent lookup
returns a status and fills an inode handle; tests verify the inode and owning
block, require one outstanding cache acquisition on success, and release that
block as the caller. Additional cases check independent handles and simulate
directory data becoming unavailable immediately on release.

To debug, run `gdb tests/.build/fs_lookup`, then `break fs_lookup_parent` and
`run`. To stop at one specific case, use e.g. `break parent if which == 2`.
No fork or signal configuration is needed.

Run `make -C tests coverage` for per-function line coverage and an annotated
branch report in `tests/fs.c.gcov`, or `make -C tests sanitize` for AddressSanitizer
and UndefinedBehaviorSanitizer checks. Coverage reports still generate when
tests fail. Parent lookup expectations follow `fs_create`: absolute paths with
a nonempty leaf and no trailing slash; the leaf itself need not exist. These
are regression tests for intended behavior, so existing lookup bugs fail them.
The cache stub keeps blocks resident; real cache eviction is outside this suite.

### Adding tests

- Add a kernel case to the relevant suite's `cases` array. Kernel cases return
  `1` for success and `0` for failure, and `REQUIRE` reports a failed assertion.
  For a new kernel suite, add its source to `src/sources.mk` and call its entry
  point from `run_kernel_tests()`.
- Add a scheduler regression to the `scheduler_cases` table in
  `src/tests/scheduler_cases.c`. The runner resets the scheduler and test allocator
  before every case.
- Add a host case to its suite's group table. For a new host suite, create a
  source file under `tests/`, add its basename to `HOST_SUITES` in
  `tests/Makefile`, and list any additional objects as prerequisites of that
  suite's executable. Each suite supplies its own `main` and can call
  `host_run_groups()` with its case table and per-case setup function.
