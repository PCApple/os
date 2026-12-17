#include "scheduler_fixture.h"

int scheduler_init_stack(tcb_t *task);

static int start_scheduler(void) {
    REQUIRE(thread_init() == 0);
    REQUIRE(scheduler_init() == 0);
    return 1;
}

static int idle_is_selected(void) {
    REQUIRE(start_scheduler());
    REQUIRE(scheduler.size == 1);
    REQUIRE(scheduler.current && scheduler.current->is_idle);
    REQUIRE(scheduler_find_next() == 0);
    REQUIRE(scheduler.run_queue[0].obj == scheduler.current);
    return 1;
}

static int heap_removes_in_order(void) {
    tcb_t tasks[7] = {0};
    heap_node_t heap[TEST_COUNT(tasks) + 1] = {0};
    for (unsigned i = 0; i < TEST_COUNT(tasks); ++i)
        REQUIRE(heap_insert(heap, &tasks[i], i + 1) == 0);

    for (unsigned count = TEST_COUNT(tasks); count > 0; --count) {
        REQUIRE(heap[0].prio == TEST_COUNT(tasks) + 1 - count);
        REQUIRE(heap_remove(heap, &heap[0]) == 0);
        for (unsigned i = 1; i < count - 1; ++i)
            REQUIRE(heap[(i - 1) / 2].prio <= heap[i].prio);
    }
    REQUIRE(get_heap_size(heap) == 0);
    return 1;
}

static int heap_scan_stays_inside_run_queue(void) {
    tcb_t task = {0};
    for (unsigned i = 0; i < MAX_TASKS; ++i)
        scheduler.run_queue[i] = (heap_node_t){&task, i};
    scheduler.size = MAX_TASKS;

    /* The wait queue physically follows the run queue. Its contents must
     * never contribute to the run queue length, even when ready slots fill. */
    scheduler.wait_queue[0] = &task;
    REQUIRE(get_heap_size(scheduler.run_queue) == MAX_TASKS);
    return 1;
}

static int full_queue_rejection_preserves_if(void) {
    tcb_t candidate = {.c = 1, .t = 4};
    scheduler.size = MAX_TASKS;
    __asm__ volatile ("sti" : : : "memory");
    uint32_t before = interrupt_flags();
    int result = scheduler_create_task(&candidate, candidate.t);
    uint32_t after = interrupt_flags();
    __asm__ volatile ("cli" : : : "memory");
    REQUIRE(result == -1);
    REQUIRE((before & INTERRUPT_ENABLE) && (after & INTERRUPT_ENABLE));
    return 1;
}

static int rms_rejection_preserves_if(void) {
    REQUIRE(start_scheduler());
    tcb_t candidate = {.c = 2, .t = 1};
    __asm__ volatile ("sti" : : : "memory");
    uint32_t before = interrupt_flags();
    int result = scheduler_create_task(&candidate, candidate.t);
    uint32_t after = interrupt_flags();
    __asm__ volatile ("cli" : : : "memory");
    REQUIRE(result == -1);
    REQUIRE((before & INTERRUPT_ENABLE) && (after & INTERRUPT_ENABLE));
    return 1;
}

static int idle_is_excluded_from_admission_bound(void) {
    REQUIRE(start_scheduler());
    tcb_t candidate = {.c = 9, .t = 10, .budget = 9, .state = INITIALIZED};
    REQUIRE(scheduler_create_task(&candidate, candidate.t) == 0);
    REQUIRE(scheduler.size == 2);
    REQUIRE(scheduler.run_queue[0].obj == &candidate);
    REQUIRE(!(interrupt_flags() & INTERRUPT_ENABLE));
    return 1;
}

static int admission_counts_waiting_tasks(void) {
    REQUIRE(start_scheduler());
    tcb_t waiting = {.c = 3, .t = 5, .state = RUNNABLE};
    tcb_t candidate = {.c = 3, .t = 5, .budget = 3, .state = INITIALIZED};
    scheduler.wait_queue[0] = &waiting;
    scheduler.wait_queue_size = 1;
    REQUIRE(scheduler_create_task(&candidate, candidate.t) == -1);
    REQUIRE(scheduler.size == 1);
    REQUIRE(scheduler.wait_queue[0] == &waiting);
    return 1;
}

static int admission_rejects_zero_period(void) {
    REQUIRE(start_scheduler());
    tcb_t candidate = {.t = 0, .state = INITIALIZED};
    REQUIRE(scheduler_create_task(&candidate, candidate.t) == -1);
    REQUIRE(scheduler.size == 1);
    return 1;
}

static int tick_charges_only_the_running_task(void) {
    tcb_t running = {.c = 2, .t = 4, .budget = 2, .state = RUNNING};
    tcb_t ready = {.c = 1, .t = 8, .budget = 1, .state = RUNNABLE};
    REQUIRE(heap_insert(scheduler.run_queue, &running, running.t) == 0);
    REQUIRE(heap_insert(scheduler.run_queue, &ready, ready.t) == 0);
    scheduler.size = 2;
    scheduler.current = &running;

    scheduler_handle_tick();
    REQUIRE(running.budget == 1);
    REQUIRE(ready.budget == 1);
    REQUIRE(scheduler.current == &running);
    return 1;
}

static int waiting_task_wakes_at_its_period_boundary(void) {
    tcb_t waiting = {.c = 2, .t = 5, .period_cnt = 3, .state = RUNNABLE};
    scheduler.wait_queue[0] = &waiting;
    scheduler.wait_queue_size = 1;

    scheduler_check_wait_queue();
    REQUIRE(waiting.budget == 0 && scheduler.wait_queue_size == 1);
    scheduler_check_wait_queue();
    REQUIRE(waiting.budget == waiting.c && scheduler.wait_queue_size == 0);
    REQUIRE(scheduler.size == 1 && scheduler.run_queue[0].obj == &waiting);
    REQUIRE(waiting.period_cnt % waiting.t == 0);
    return 1;
}

static void resume_test(void *task) {
    __asm__ volatile ("cli" : : : "memory");
    scheduler_context_switch(scheduler.current, task);
}

static int wakeup_does_not_remove_the_wrong_task(void) {
    tcb_t running = {.tid = 1, .c = 1, .t = 4, .budget = 1, .state = RUNNING};
    tcb_t waiting = {
        .tid = 2, .c = 1, .t = 2, .period_cnt = 1, .state = RUNNABLE,
        .eip = resume_test, .args = &running,
    };
    waiting.frame = mem_kalloc(PAGE_SIZE);
    REQUIRE(waiting.frame);
    waiting.esp = (uint8_t *)waiting.frame + PAGE_SIZE;
    scheduler_init_stack(&waiting);

    REQUIRE(heap_insert(scheduler.run_queue, &running, running.t) == 0);
    scheduler.current = &running;
    scheduler.size = 1;
    /* Preserve the test stack as the running task's stack on preemption. */
    scheduler.has_switched = 1;
    scheduler.wait_queue[0] = &waiting;
    scheduler.wait_queue_size = 1;

    scheduler_handle_tick();
    REQUIRE(running.budget == 0);
    REQUIRE(scheduler.wait_queue_size == 1 && scheduler.wait_queue[0] == &running);
    REQUIRE(scheduler.size == 1 && scheduler.run_queue[0].obj == &waiting);
    REQUIRE(waiting.budget == waiting.c);
    return 1;
}

static int cleanup_reuses_exited_tcb(void) {
    REQUIRE(thread_init() == 0);
    tcb_t *first = thread_get_new_tcb();
    REQUIRE(first);
    first->frame = mem_kalloc(PAGE_SIZE);
    REQUIRE(first->frame);
    first->state = ZOMBIE;
    for (unsigned i = 1; i < MAX_TASKS; ++i) {
        tcb_t *task = thread_get_new_tcb();
        REQUIRE(task);
        task->state = INITIALIZED;
    }
    REQUIRE(thread_get_new_tcb() == NULL);
    scheduler.zombie_queue[0] = first;
    scheduler.zombie_queue_size = 1;

    scheduler_thread_clean();
    REQUIRE(scheduler.zombie_queue_size == 0);
    REQUIRE(thread_get_new_tcb() == first);
    return 1;
}

static void record_argument(void *arg) {
    *(int *)arg = 1;
}

static int failed_admission_releases_tcb(void) {
    REQUIRE(start_scheduler());
    thread_args_t rejected = {.c = 2, .t = 1};
    for (unsigned i = 0; i < MAX_TASKS; ++i)
        REQUIRE(thread_create(record_argument, &rejected) == -1);

    thread_args_t valid = {.c = 1, .t = 4};
    REQUIRE(thread_create(record_argument, &valid) >= 0);
    REQUIRE(scheduler.size == 2);
    return 1;
}

/* Link the production scheduler with a stack protector so an overwritten
 * frame can fail its context-switch case and return control to the runner. */
uintptr_t __stack_chk_guard = 0x8a5f32c7u;
static intptr_t switch_checkpoint[5];
static int checking_switch;

void __stack_chk_fail(void) __attribute__((noreturn));
void __stack_chk_fail_local(void)
    __attribute__((alias("__stack_chk_fail"), noreturn, visibility("hidden")));

void __stack_chk_fail(void) {
    if (checking_switch) __builtin_longjmp(switch_checkpoint, 1);
    printk("Unexpected scheduler stack corruption\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

static int switch_to_worker(uint32_t previous_period) {
    REQUIRE(start_scheduler());
    int ran = 0;
    thread_args_t args = {.c = 1, .t = 4, .args = &ran};
    int tid = thread_create(record_argument, &args);
    REQUIRE(tid >= 0);
    int index = scheduler_get_idx_by_tid((uint32_t)tid);
    REQUIRE(index >= 0);
    tcb_t *worker = scheduler.run_queue[index].obj;
    tcb_t *previous = scheduler.current;
    worker->period_cnt = 0;
    previous->period_cnt = previous_period;
    scheduler.has_switched = 1;

    if (__builtin_setjmp(switch_checkpoint)) {
        checking_switch = 0;
        printk("Context switch corrupted its stack frame\n");
        return 0;
    }
    checking_switch = 1;
    int result = scheduler_preempt();
    checking_switch = 0;
    REQUIRE(result == 0 && ran == 1);
    REQUIRE(scheduler.current == previous);
    REQUIRE(scheduler.zombie_queue_size == 1 && scheduler.zombie_queue[0] == worker);
    return 1;
}

static int context_switch_runs_and_reaps_worker(void) {
    REQUIRE(switch_to_worker(0));
    scheduler_thread_clean();
    REQUIRE(scheduler.zombie_queue_size == 0);
    return 1;
}

static int context_switch_handles_initial_period_counter(void) {
    return switch_to_worker(UINT32_MAX);
}

typedef struct {
    uint32_t tids[2];
    unsigned count;
} worker_trace_t;

static void record_running_tid(void *arg) {
    worker_trace_t *trace = arg;
    if (trace->count < TEST_COUNT(trace->tids))
        trace->tids[trace->count] = scheduler.current->tid;
    ++trace->count;
}

static int shorter_period_worker_runs_first(void) {
    REQUIRE(start_scheduler());
    worker_trace_t trace = {0};
    thread_args_t slow = {.c = 1, .t = 8, .args = &trace};
    thread_args_t fast = {.c = 1, .t = 4, .args = &trace};
    int slow_tid = thread_create(record_running_tid, &slow);
    REQUIRE(slow_tid >= 0);
    int fast_tid = thread_create(record_running_tid, &fast);
    REQUIRE(fast_tid >= 0 && fast_tid != slow_tid);

    tcb_t *idle = scheduler.current;
    idle->period_cnt = 0;
    /* Use the boot test stack as the idle task's saved context. */
    scheduler.has_switched = 1;
    REQUIRE(scheduler_preempt() == 0);

    REQUIRE(trace.count == TEST_COUNT(trace.tids));
    REQUIRE(trace.tids[0] == (uint32_t)fast_tid);
    REQUIRE(trace.tids[1] == (uint32_t)slow_tid);
    REQUIRE(scheduler.current == idle && scheduler.size == 1);
    REQUIRE(scheduler_get_idx_by_tid((uint32_t)fast_tid) == -1);
    REQUIRE(scheduler_get_idx_by_tid((uint32_t)slow_tid) == -1);
    return 1;
}

typedef struct {
    unsigned stage;
    uint32_t budget_after_resume;
} periodic_worker_t;

static void run_until_budget_expires(void *arg) {
    periodic_worker_t *worker = arg;
    worker->stage = 1;
    /* Enter the tick handler with interrupts masked, as IRQ0 would. */
    __asm__ volatile ("cli" : : : "memory");
    scheduler_handle_tick();
    worker->budget_after_resume = scheduler.current->budget;
    worker->stage = 2;
}

static int expired_worker_resumes_after_replenishment(void) {
    REQUIRE(start_scheduler());
    periodic_worker_t progress = {0};
    thread_args_t args = {.c = 1, .t = 3, .args = &progress};
    int tid = thread_create(run_until_budget_expires, &args);
    REQUIRE(tid >= 0);
    int index = scheduler_get_idx_by_tid((uint32_t)tid);
    REQUIRE(index >= 0);
    tcb_t *worker = scheduler.run_queue[index].obj;
    tcb_t *idle = scheduler.current;
    worker->period_cnt = 0;
    idle->period_cnt = 0;
    scheduler.has_switched = 1;

    REQUIRE(scheduler_preempt() == 0);
    REQUIRE(progress.stage == 1 && worker->budget == 0);
    REQUIRE(scheduler.current == idle && scheduler.size == 1);
    REQUIRE(scheduler.wait_queue_size == 1 && scheduler.wait_queue[0] == worker);

    scheduler_handle_tick();
    REQUIRE(progress.stage == 1 && scheduler.current == idle);
    REQUIRE(scheduler.wait_queue_size == 1);

    scheduler_handle_tick();
    REQUIRE(progress.stage == 2 && progress.budget_after_resume == args.c);
    REQUIRE(scheduler.wait_queue_size == 0);
    REQUIRE(scheduler.current == idle && scheduler.size == 1);
    return 1;
}

static int init_handles_tcb_allocation_failure(void) {
    fail_next_allocation();
    REQUIRE(thread_init() == -1);
    REQUIRE(tcb_array == NULL && tcb_count == 0);
    return 1;
}

static int init_handles_idle_stack_allocation_failure(void) {
    REQUIRE(thread_init() == 0);
    fail_next_allocation();
    /* The current bug writes a synthetic stack just below PAGE_SIZE.
     * Preserve those low-memory bytes when exercising it during boot. */
    uint8_t saved[64];
    void *low_stack = (void *)(PAGE_SIZE - sizeof(saved));
    memcpy(saved, low_stack, sizeof(saved));
    int result = scheduler_init();
    memcpy(low_stack, saved, sizeof(saved));
    REQUIRE(result == -1);
    REQUIRE(scheduler.current == NULL);
    return 1;
}

const kernel_test_case_t scheduler_cases[] = {
    {"idle is selected when no worker is ready", idle_is_selected, 0},
    {"heap removal keeps priorities ordered", heap_removes_in_order, 0},
    {"a full run queue stays inside its backing array", heap_scan_stays_inside_run_queue, 0},
    {"IRQ0 restores the interrupted registers", irq_preserves_registers, 0},
    {"full queue rejection restores interrupt state", full_queue_rejection_preserves_if, 0},
    {"RMS rejection restores interrupt state", rms_rejection_preserves_if, 0},
    {"idle does not reduce the RMS admission bound", idle_is_excluded_from_admission_bound, 0},
    {"RMS admission counts tasks waiting for a new period", admission_counts_waiting_tasks, 0},
    {"admission rejects zero-period tasks", admission_rejects_zero_period, 0},
    {"a tick charges budget only to the running task", tick_charges_only_the_running_task, 0},
    {"a waiting task wakes at its period boundary", waiting_task_wakes_at_its_period_boundary, 0},
    {"simultaneous wakeup and expiration move the right tasks", wakeup_does_not_remove_the_wrong_task, 0},
    {"cleanup makes an exited TCB slot available", cleanup_reuses_exited_tcb, 0},
    {"rejected threads do not consume TCB slots", failed_admission_releases_tcb, 0},
    {"context switch runs a worker and returns on exit", context_switch_runs_and_reaps_worker, 0},
    {"context switch handles the initial period counter", context_switch_handles_initial_period_counter, 0},
    {"thread init handles TCB allocation failure", init_handles_tcb_allocation_failure, 0},
    {"scheduler init handles idle stack allocation failure", init_handles_idle_stack_allocation_failure, 0},
    {"shorter-period worker runs first and both workers exit", shorter_period_worker_runs_first, 0},
    {"expired worker resumes after its budget is replenished", expired_worker_resumes_after_replenishment, 0},
};

const unsigned scheduler_case_count = TEST_COUNT(scheduler_cases);
