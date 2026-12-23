# Ideas

## Block the shell thread while it waits for keyboard input

**Status** — Proposed

Let the shell sleep when the keyboard queue is empty so other threads can
run or the CPU can idle. Keep line editing and echo in
[`terminal_readline()`](src/terminal.c).

### Input path

1. Add a blocking read to the [keyboard driver](src/keyboard_driver.c).
   Keep `keyboard_read_key()` available for nonblocking callers and tests.
2. If a character is queued, consume it immediately. Otherwise, register
   the current thread on a keyboard wait queue, mark it blocked, and
   switch away. Recheck the queue in a loop after waking.
3. In IRQ1, wake one reader only after successfully queuing a character.
   Leave dispatch to the [scheduler](src/scheduler.c) at a safe point.

### Scheduler constraints

- Prevent lost wakeups. On this single-core kernel, mask interrupts across
  the empty check and registration of the blocked thread. Protect dequeue
  too (see KBD-005 in [KNOWN_BUGS.md](KNOWN_BUGS.md)). Preserve interrupt
  state across the switch so IRQ1 can run while the reader sleeps.
- Keep I/O waits separate from the RMS budget wait queue. Continue tracking
  periods while blocked. A keypress must never refill a budget, and a period
  boundary alone must never wake a reader still waiting for input.
- Consider reusable `scheduler_block_current()` and `scheduler_wake_one()`
  operations for future disk I/O, pipes, and blocking semaphores.

### Checks before enabling it

- With no input, verify the shell stops polling and another worker progresses.
- Inject one key as the reader blocks. It must arrive without a second key.
- Type a burst before the shell reads. Verify FIFO order and one echo per key.
- Test a keypress with an exhausted budget and a period boundary with no input.
  The reader should run only once both input and budget are available.

## Switch the block cache to least recently used (LRU) eviction

**Status** — Proposed

Replace round-robin eviction in [block_cache.c](src/block_cache.c) with
LRU while keeping the filesystem-facing API stable. Review the existing
[LRU cache header](src/include/lru_cache.h) for reusable code.

- Mark each hit or successful load as most recently used. Prefer empty
  slots, then evict the least recently used unpinned block.
- Preserve dirty blocks if writeback fails and return failure if every
  slot is pinned.
- Extend the [block cache tests](src/tests/block_cache.c). Fill the cache,
  reread the oldest block, then load a new block. Verify the second-oldest
  block was evicted and the reread block remains cached.
- Compare disk reads against round-robin on the same workload to measure
  whether LRU helps.
