My operating system

Run `./build.sh` from the repository root to build `casos` in that root and generate
disassembly in `src/dissasm/`. If the boot image is mounted at `/mnt/casos`,
the script also copies the kernel into its boot directory. Run `./run.sh`
or `./run.sh normal` to boot QEMU using the disk images in `src/`.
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

The kernel runs block-cache, filesystem, and scheduler tests on boot. Their
cases live under `src/tests/`, with a shared runner in `src/tests.c`. Use a
disposable writable ATA drive 1 for the disk-backed tests in QEMU.

Run `make -C tests scheduler` to run just the scheduler suite headlessly in
QEMU without disk images. It uses the same cases as the boot suite. Cases in
`src/tests/scheduler_cases.c` cover the ready heap, RMS admission, budget
and period updates, task slot reuse, context switches, and allocation failures.
The fixture masks hardware interrupts so cases can drive ticks deterministically
and enter the real IRQ0 assembly stub with a software interrupt. The target
prints each result and exits nonzero on a failed case, guest crash, or timeout.
The regressions for existing scheduler bugs fail until those bugs are fixed.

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
