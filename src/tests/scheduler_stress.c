/* Test-only entry point. The PIT is the sole source of scheduler ticks. */
#include "../include/gdt.h"
#include "../include/mem.h"
#include "../include/pit.h"
#include "../include/strings.h"
#include "../include/thread.h"

extern int register_probe(unsigned seed);
extern void scheduler_thread_clean(void);
extern void __real_scheduler_handle_tick(void);
extern char *pool_bitmap;
extern uint32_t total_pages;
uintptr_t __stack_chk_guard = 0x8a5f32c7u;

static volatile unsigned ticks;
static unsigned switches, last_tid;
static volatile unsigned exited;
static unsigned idle_pages;
static int check_reaping, long_run;
static const char *scenario;
static int model_enabled;
static volatile unsigned ran;
static volatile unsigned probes;
static unsigned limit;

void terminal_writestring(const char *s) {
    while (*s) outb(*s++, 0xe9);
}

static void number(unsigned n) {
    char buf[12];
    itoa(buf, 'd', n);
    terminal_writestring(buf);
}

static __attribute__((noreturn)) void finish(const char *failure) {
    irq_save();
    terminal_writestring(failure ? "FAIL: " : "PASS");
    if (failure) terminal_writestring(failure);
    terminal_writestring(" [ticks=");
    number(ticks);
    terminal_writestring(", IRQ-sampled switches=");
    number(switches);
    if (exited) {
        terminal_writestring(", child runs=");
        number(exited);
    }
    terminal_writestring("]\n");
    outl(failure ? 0x11 : 0x10, 0xf4);
    for (;;) __asm__ volatile ("cli; hlt");
}
#define CHECK(expr) do { if (!(expr)) finish(#expr); } while (0)
#define CASE(name) (strcmp(scenario, name) == 0)

void __stack_chk_fail(void) { finish("stack guard"); }

static unsigned slot(tcb_t *task) {
    CHECK((uintptr_t)task >= (uintptr_t)tcb_array &&
          (uintptr_t)task < (uintptr_t)(tcb_array + MAX_TASKS));
    return task - tcb_array;
}

/* Sample at IRQ entry, when no queue mutation is in progress. */
static void validate(void) {
    uint8_t seen[MAX_TASKS] = {0};
    heap_t *q = scheduler.run_queue;
    CHECK(q && q->size && q->size <= q->capacity && q->capacity == MAX_TASKS);
    CHECK(q->size + scheduler.wait_queue_size + scheduler.zombie_queue_size == tcb_count);
    CHECK(tcb_count <= MAX_TASKS);
    unsigned running = 0, idle = 0;
    for (unsigned i = 0; i < q->size; ++i) {
        tcb_t *t = q->buffer[i].obj;
        CHECK(!seen[slot(t)]++);
        CHECK(t->state == RUNNING || t->state == INITIALIZED || t->state == RUNNABLE);
        CHECK(t->budget && (t->is_idle || t->budget <= t->c));
        CHECK(q->buffer[i].prio == t->t);
        if (i) CHECK(q->buffer[(i-1)/2].prio <= t->t);
        if (t->is_idle) ++idle;
        if (t->state == RUNNING) {
            CHECK(t == scheduler.current);
            ++running;
        }
    }
    CHECK(running == 1 && idle == 1);
    for (unsigned i = 0; i < scheduler.wait_queue_size; ++i) {
        tcb_t *t = scheduler.wait_queue[i];
        CHECK(!seen[slot(t)]++ && !t->is_idle && !t->budget && t->state == RUNNABLE);
    }
    for (unsigned i = 0; i < scheduler.zombie_queue_size; ++i) {
        tcb_t *t = scheduler.zombie_queue[i];
        CHECK(!seen[slot(t)]++ && t->state == ZOMBIE);
    }
    for (unsigned i = 0; i < MAX_TASKS; ++i)
        CHECK(!!seen[i] == (tcb_array[i].state != UNUSED));
}

typedef struct {
    unsigned cost, period, left, tid, service;
} job_t;
static job_t jobs[6];
static unsigned count;

/* Independent periodic releases and linear selection. Ties can run in either
 * order, provided each task gets its reservation within the period. */
static void compare_interval(unsigned time) {
    unsigned best = UINT32_MAX;
    job_t *actual = NULL;
    for (unsigned i = 0; i < count; ++i) {
        job_t *job = &jobs[i];
        if (time % job->period == 0) {
            CHECK(job->left == 0);
            job->left = job->cost;
        }
        if (job->left && job->period < best) best = job->period;
        if (job->tid == scheduler.current->tid) actual = job;
    }
    if ((best == UINT32_MAX && !scheduler.current->is_idle) ||
        (best != UINT32_MAX && (!actual || actual->period != best))) {
        terminal_writestring("expected period=");
        if (best == UINT32_MAX) terminal_writestring("idle");
        else number(best);
        terminal_writestring(", actual=");
        if (scheduler.current->is_idle) terminal_writestring("idle");
        else number(scheduler.current->t);
        terminal_writestring(" ");
        finish("dispatch mismatch");
    }
    if (best == UINT32_MAX) {
        CHECK(scheduler.current->is_idle && !ran);
    } else {
        CHECK(actual && actual->period == best && actual->left);
        CHECK(ran == actual->tid);
        CHECK(scheduler.current->budget == actual->left);
        --actual->left;
        ++actual->service;
    }
}

static unsigned pages_used(void);

void __wrap_scheduler_handle_tick(void) {
    validate();
    unsigned tid = scheduler.current->tid;
    if (ticks && tid != last_tid) ++switches;
    last_tid = tid;
    /* Initial period counters start at -1. The first IRQ releases tick zero. */
    if (check_reaping && ticks == 100) {
        CHECK(exited == 1 && scheduler.current->is_idle);
        CHECK(scheduler.zombie_queue_size == 0 && tcb_count == 1);
        CHECK(pages_used() == idle_pages);
        finish(NULL);
    }
    if (ticks && model_enabled) {
        compare_interval(ticks - 1);
        if (ticks == limit || (long_run && switches >= 100000)) {
            for (unsigned i = 0; i < count; ++i) CHECK(jobs[i].service);
            if (count) CHECK(probes);
            if (long_run) CHECK(switches >= 100000 && probes >= 50000);
            finish(NULL);
        }
    }
    ran = 0;
    ++ticks;
    __real_scheduler_handle_tick();
}

static __attribute__((noinline)) void nested(unsigned depth, unsigned id) {
    volatile unsigned local[8];
    for (unsigned i = 0; i < 8; ++i) local[i] = id + depth + i;
    if (depth) nested(depth - 1, id);
    else {
        ran = id;
        CHECK(register_probe(id));
        ++probes;
        CHECK(scheduler.current->tid == id);
    }
    for (unsigned i = 0; i < 8; ++i) CHECK(local[i] == id + depth + i);
}

static void periodic(void *arg) {
    job_t *job = arg;
    for (;;) nested(4, job->tid);
}

static void add(unsigned cost, unsigned period) {
    CHECK(count < sizeof(jobs)/sizeof(jobs[0]));
    job_t *job = &jobs[count++];
    job->cost = cost;
    job->period = period;
    thread_args_t args = {.c = cost, .t = period, .args = job};
    int tid = thread_create(periodic, &args);
    CHECK(tid > 0);
    job->tid = tid;
}

static unsigned pages_used(void) {
    unsigned used = 0;
    for (unsigned i = 0; i < total_pages; ++i)
        used += (pool_bitmap[i / 8] >> (i % 8)) & 1;
    return used;
}

static void child(void *arg) {
    (void)arg;
    ++exited;
}

static void lifecycle(void *arg) {
    (void)arg;
    unsigned baseline = pages_used();
    unsigned batch = CASE("capacity") ? MAX_TASKS - 2 : 1;
    unsigned rounds = batch == 1 ? 10000 : 8;
    thread_args_t args = {.c = 1, .t = 1000};
    for (unsigned round = 1; round <= rounds; ++round) {
        uint32_t flags = irq_save();
        for (unsigned i = 0; i < batch; ++i) CHECK(thread_create(child, &args) > 0);
        if (batch > 1) CHECK(thread_create(child, &args) == -1);
        irq_restore(flags);
        /* Children outrank this worker, but cannot run until PIT preemption. */
        while (exited < round * batch) __asm__ volatile ("hlt");
        flags = irq_save();
        CHECK(scheduler.zombie_queue_size == 1);
        scheduler_thread_clean();
        CHECK(tcb_count == 2 && scheduler.run_queue->size == 2);
        irq_restore(flags);
    }
    CHECK(exited == batch * rounds && ticks >= rounds);
    CHECK(pages_used() == baseline);
    finish(NULL);
}

static volatile int stage;
static void high(void *arg) {
    (void)arg;
    stage = 1;
    while (stage == 1) __asm__ volatile ("pause");
    CHECK(stage == 2);
    CHECK(scheduler.wait_queue_size == 1);
    stage = 3;
}

static void low(void *arg) {
    (void)arg;
    CHECK(stage == 1);
    stage = 2;
    while (stage == 2) __asm__ volatile ("pause");
    CHECK(stage == 3 && scheduler.zombie_queue_size == 1);
    finish(NULL);
}

/* Observe the effective i386 call-site alignment before the C prologue. */
extern void alignment_worker(void *arg);
void check_alignment(uintptr_t caller_sp) {
    terminal_writestring("call-site ESP mod 16=");
    number(caller_sp % 16);
    terminal_writestring(" ");
    CHECK(caller_sp % 16 == 0);
    finish(NULL);
}

static void rounding_worker(void *arg) {
    uint16_t wanted = *(uint16_t *)arg;
    __asm__ volatile ("fldcw %0" : : "m"(wanted));
    for (;;) {
        uint16_t actual;
        __asm__ volatile ("hlt; fnstcw %0" : "=m"(actual) : : "memory");
        if (actual != wanted) {
            terminal_writestring("expected x87 control word=");
            number(wanted);
            terminal_writestring(", actual=");
            number(actual);
            terminal_writestring(" ");
            finish("rounding mode changed across preemption");
        }
        if (ticks >= 100 && switches > 2) finish(NULL);
    }
}

static void reject_invalid(void *arg) {
    (void)arg;
    unsigned before = pages_used();
    thread_args_t invalid[] = {
        {.c = 0, .t = 4}, {.c = 1, .t = 0}, {.c = 2, .t = 1},
        {.c = 7, .t = 8} /* Combined load exceeds the RMS bound. */
    };
    for (unsigned i = 0; i < 256; ++i) {
        CHECK(thread_create(child, &invalid[i % 4]) == -1);
        CHECK(tcb_count == 2 && scheduler.run_queue->size == 2);
    }
    CHECK(!exited && pages_used() == before);
    finish(NULL);
}

static void random_jobs(unsigned seed) {
    for (unsigned i = 0; i < 6; ++i) {
        seed = seed * 1664525u + 1013904223u;
        unsigned t = 12 + seed % 25;
        seed = seed * 1664525u + 1013904223u;
        add(1 + (seed >> 16) % 2, t);
    }
}

void init(unsigned magic, multiboot_info_t *info) {
    irq_save();
    CHECK(magic == 0x2badb002 && (info->flags & MULTIBOOT_INFO_CMDLINE));
    scenario = (const char *)info->cmdline;
    for (const char *p = scenario; *p; ++p) if (*p == ' ') scenario = p + 1;
    CHECK(!gdt_init() && mem_init(info) > 0);
    PIC_init();
    PIC_disable();
    idt_init();
    CHECK(!thread_init() && !scheduler_init());
    model_enabled = 1;
    limit = 1024;
    if (CASE("nonharmonic")) {
        add(2, 11); add(2, 7); add(1, 5);
        limit = 770;
    } else if (CASE("ties")) {
        add(1, 8); add(2, 8); add(2, 8);
    } else if (CASE("full")) add(7, 7);
    else if (CASE("unit")) add(1, 1);
    else if (CASE("idle")) limit = 32;
    else if (CASE("switches")) {
        long_run = 1;
        add(1, 4); add(1, 2);
        limit = 110000;
    } else if (CASE("rollover")) {
        add(1, 5);
        scheduler.run_queue->buffer[0].obj->period_cnt = UINT32_MAX - 1;
        limit = 16;
    } else if (CASE("reap")) {
        model_enabled = 0;
        check_reaping = 1;
        idle_pages = pages_used();
        thread_args_t args = {.c = 1, .t = 4};
        CHECK(thread_create(child, &args) > 0);
    } else if (CASE("alignment") || CASE("reject")) {
        model_enabled = 0;
        thread_args_t args = {.c = 1, .t = 4};
        CHECK(thread_create(CASE("reject") ? reject_invalid : alignment_worker, &args) > 0);
    } else if (CASE("x87")) {
        model_enabled = 0;
        static uint16_t modes[] = {0x077f, 0x0b7f};
        thread_args_t a = {.c = 1, .t = 4, .args = &modes[0]};
        thread_args_t b = {.c = 1, .t = 5, .args = &modes[1]};
        CHECK(thread_create(rounding_worker, &a) > 0);
        CHECK(thread_create(rounding_worker, &b) > 0);
    } else if (CASE("capacity") || CASE("lifecycle")) {
        model_enabled = 0;
        thread_args_t parent = {.c = 100000, .t = 1000000};
        CHECK(thread_create(lifecycle, &parent) > 0);
    } else if (CASE("exit")) {
        model_enabled = 0;
        thread_args_t a = {.c = 1, .t = 5}, b = {.c = 1, .t = 9};
        CHECK(thread_create(low, &b) > 0 && thread_create(high, &a) > 0);
    } else if (strlen(scenario) == 7 && !memcmp((void *)scenario, "random", 6) && scenario[6] >= '1' && scenario[6] <= '8') {
        random_jobs(scenario[6] - '0');
    } else finish("unknown scenario");
    CHECK(!pit_init(1000));
    IRQ_clear_mask(0);
    scheduler_run();
    for (;;) __asm__ volatile ("hlt");
}
