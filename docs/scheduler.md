# Remembering the CASOS scheduler

**The running thread stays in the heap.** Each timer tick updates budgets and queue membership, then the scheduler looks at the heap root. If the root is still the current thread, execution continues on the same stack. If a different thread wins, switching stacks lets that thread pick up where it left off.

Start in [scheduler.c](../src/scheduler.c) with `scheduler_handle_tick`, then follow `scheduler_preempt` → `scheduler_context_switch` → [cxt_switch.S](../src/asm/cxt_switch.S).

## Where the thread and scheduler code meet

| File | What lives here |
| --- | --- |
| [tcb.h](../src/include/tcb.h) | Shared thread states, `tcb_t` and the 64-slot limit `MAX_TASKS`. |
| [thread.c](../src/thread.c) | Defines `tcb_array` and `tcb_count`. Initializes the pool, hands out slots and creates workers. |
| [scheduler.c](../src/scheduler.c) | Defines `scheduler`. Creates idle, admits workers, manages queues, switches stacks and cleans up exited threads. |

[thread.h](../src/include/thread.h) and [scheduler.h](../src/include/scheduler.h) both include `tcb.h`. Neither includes the other. Each C file includes its own public header first, then the other module’s header and the dependencies its implementation uses.

- At boot, `scheduler_init()` calls `thread_get_new_tcb()` for idle. This is why `thread_init()` must run first.
- When creating a worker, `thread_create()` calls `scheduler_create_task()` to admit the new TCB into the run queue.

### Three counts worth distinguishing

- `tcb_count` is the next unused pool index. It advances on allocation, even if admission later fails.
- `scheduler.size` counts heap entries, including idle and the running worker when present.
- `scheduler.wait_queue_size` counts threads waiting for budget. When a worker moves from the heap to the wait queue, these two queue counts change and `tcb_count` stays put.

### Why the filesystem needs the pool

[thread.h](../src/include/thread.h) declares the pool globals with `extern`. In [fs.c](../src/fs.c), `fs_current_table()` computes the current thread’s file descriptor table as `1 + (scheduler.current - tcb_array)`. A thread in slot 3 uses table 4 regardless of its TID. Table 0 is the fallback when there is no current thread.

`fs_inode_is_open()` skips tables beyond the allocated range and those belonging to `ZOMBIE` or `UNUSED` slots. If you add slot reuse, check that the previous occupant’s file descriptors are cleared before the new thread inherits that table index.

## What determines who runs?

[thread_create](../src/thread.c) passes the thread's period as its min-heap priority. This is rate-monotonic scheduling (RMS). **Shorter periods win.** A budget controls how long a thread can run before it must wait. Spending budget leaves its priority unchanged.

| Field in the [thread control block](../src/include/tcb.h) | How to read it |
| --- | --- |
| `t` | Period in timer ticks. The PIT frequency determines the wall-clock duration. |
| `c` | Budget granted at each period boundary. |
| `budget` | Remaining allowance. A refill replaces any leftover budget. |
| `period_cnt` | Counter advanced even while waiting. A multiple of `t` triggers a refill. |
| `frame`, `esp` | Base of the allocated stack page and saved stack pointer for the next restore. |
| `eip`, `args` | Original entry function and its argument. The saved stack holds the resume address after a switch. |

The [scheduler](../src/include/scheduler.h) tracks three collections of pointers to those same TCBs.

- **Run queue** — a [min-heap](../src/heap.c) of `scheduler.size` entries. `scheduler.current` identifies the running thread.
- **Wait queue** — threads that spent their budget. A paused thread can have state `RUNNABLE` here. Check queue membership as well as state.
- **Zombie queue** — exited threads whose stacks still need freeing.

`scheduler_find_next()` checks **only index 0**. It returns 0 for an initialized, runnable or running root with positive budget, −1 for an empty heap or null root, and −2 for an ineligible root. On −2, preemption does nothing. An exhausted root can therefore hide eligible work below it.

## From boot to the first instruction

1. `thread_init()` allocates one page for TCBs. `thread_get_new_tcb()` hands out successive slots. The 64-slot limit includes idle.
2. `scheduler_init()` creates idle (TID 0), prepares its stack and sets it as current and running. At this point the CPU is still on the boot stack. Idle spins in `scheduler_busy_run` when dispatched and never spends budget.
3. `thread_create()` allocates a stack page, fills in an `INITIALIZED` TCB and calls `scheduler_create_task()`. Admission checks capacity and CPU utilization before inserting the thread. Creation itself doesn't switch stacks.
4. `scheduler_run()` disables interrupts and calls `scheduler_preempt()`. If a new worker wins, the scheduler prepares its stack and dispatches it. If only idle exists, the same-thread check skips the switch.

**Current boot path.** [init.c](../src/init.c) initializes the scheduler and runs kernel tests, then spins. The example worker creation, PIT setup, IRQ0 unmasking and `scheduler_run()` calls are commented out. The tests can exercise scheduling independently.

### Admission in numbers

For workers A with `c=1, t=4` and B with `c=2, t=5`, the requested CPU share is `1/4 + 2/5 = 0.65`. The two-worker RMS table bound is 0.828427. Both fit, and A wins whenever both are eligible.

The implementation sums the candidate and non-idle heap entries. It indexes the bound table by the existing heap size, where index zero means one task. Idle therefore counts toward the table lookup, and waiting workers disappear from both the sum and the count. In the example with idle and A already present, B is actually checked against 0.779763. It still passes.

## Trace one timer interrupt

[irq_handler](../src/int.c) routes vector 32 (IRQ0) to `scheduler_handle_tick()`. Order matters here.

1. Advance each heap thread's counter. At a period boundary, restore `budget = c` and skip charging that thread on this tick.
2. Otherwise, decrement only the running non-idle thread's positive budget. Record its **heap index** if it reaches zero.
3. `scheduler_check_wait_queue()` advances waiting counters, refills and reinserts due threads, and compacts the remaining waiters.
4. Remove the entries at the recorded indices and append them to the wait queue.
5. Acknowledge IRQ0 with `pic_send_eoi(0)` before preempting. The old thread may take a long time to return from the switch.

### Follow A through one period

Suppose A has `c=1, t=4`, runs continuously when eligible, and only idle competes. This trace follows the C accounting, assuming successful switches. The unsigned counter starts at −1 (`UINT32_MAX`).

| Tick | A's counter after tick | Budget | Who runs next and why |
| --- | ---: | ---: | --- |
| 1 | 0 | 1 | A. The counter wraps to zero, so the refill branch skips the charge. |
| 2 | 1 | 0 | Idle. A spent its last tick and moved to the wait queue. |
| 3 | 2 | 0 | Idle. A is still waiting. |
| 4 | 3 | 0 | Idle. A is still waiting. |
| 5 | 5 | 1 | A. It reaches 4, refills and reenters the heap. The wakeup code increments the counter a second time. |

That last increment explains why the boundary test expects 4 but sees 5. A resumes its existing call stack. Refill never restarts the entry function.

### When a wakeup and expiration coincide

The regression `wakeup_does_not_remove_the_wrong_task` in [scheduler_cases.c](../src/tests/scheduler_cases.c) isolates a subtle ordering bug.

| During one tick | Heap, root first | What happened |
| --- | --- | --- |
| Start | A | A has period 4 and one tick left. B has period 2 and waits. |
| Charge A | A | A reaches zero. The scheduler records index 0. |
| Wake B | B, A | B's shorter period moves it to the root. |
| Remove index 0 | A | B goes back to waiting with a full budget. A remains at the root with zero. |

The scheduler meant to remove A. The saved index changed meaning when the heap rearranged. This also explains why the root-only selection rule matters. When debugging this path, compare TIDs before and after reinsertion.

## Why switching stacks resumes a thread

`scheduler_context_switch()` changes a running predecessor to `RUNNABLE`, marks the winner `RUNNING`, and updates `scheduler.current`. The assembly then changes the CPU's stack.

- **First dispatch** uses `first_context_switch(next->esp)`. It discards the boot stack without saving it into idle's TCB.
- **Later dispatches** use `context_switch(&prev->esp, next->esp)`. Assembly pushes EBP, EBX, ESI and EDI, saves ESP through the first argument, loads the incoming ESP, pops the registers in reverse order and executes `ret`.

The key is that **`ret` reads from the incoming stack**. An interrupted worker returns into its own earlier switch call. For a brand-new worker, `scheduler_init_stack()` builds the following layout so the same restore sequence works.

```text
low addresses
saved ESP → EDI, ESI, EBX, EBP    consumed by four pops
            thread_stub           consumed by ret
            0                     dummy return address for thread_stub
            task->eip             first argument to thread_stub
            task->args            second argument
            scheduler_thread_exit extra word at the top of the stack
high addresses
```

`thread_stub` enables interrupts, calls the entry function with its argument and explicitly calls `scheduler_thread_exit()` when it returns.

## Why exit leaves a zombie

The exiting thread is still using its stack. With interrupts disabled, it cleans older zombies, marks itself `ZOMBIE`, removes itself from the heap by TID, queues itself for cleanup and preempts. The switch preserves the zombie state.

The next **exit** calls `scheduler_thread_clean()` again. Ordinary switches don't run cleanup, so the final zombie can remain allocated. Cleanup frees the stack and zeroes the TCB, but the allocation cursor `tcb_count` never goes back. Failed admission also consumes a slot.

## Review with the tests

Run `make -C tests scheduler` from the repository root. The [fixture](../src/tests/scheduler_fixture.c) lets tests drive individual ticks in QEMU. The review run reported **6 passed and 14 failed**. Basic worker ordering, exit and resumption passed. The failures group as follows.

| Failures | Where to look |
| ---: | --- |
| 3 | Heap removal order, full-heap bounds and IRQ0 register preservation. |
| 5 | Admission. Both rejection paths skip `popfl`. Idle and waiting workers distort the calculation, and a zero period gets through. |
| 2 | Waiter counter advances twice and heap indices go stale during wakeup. |
| 2 | Exited and rejected threads consume TCB slots. |
| 1 | Initial counter switch corrupts the stack frame. Inspect the still-active `itoa` calls in `scheduler_context_switch`. A ten-digit unsigned value plus a terminator needs 11 bytes, and the buffers have 10. |
| 1 | Idle stack allocation failure goes unchecked in `scheduler_init()`. |

For a quick review in GDB, break at `scheduler_handle_tick`, `scheduler_check_wait_queue` and `scheduler_context_switch`. Track `scheduler.current->tid`, the root's TID via `((tcb_t *)scheduler.run_queue[0].obj)->tid` when nonempty, and `scheduler.wait_queue_size`. At the switch, compare `prev->esp` and `next->esp` with the live ESP before and after the assembly stack load.
