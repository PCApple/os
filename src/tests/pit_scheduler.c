/* Standalone QEMU guest. Only hardware IRQ0 advances these workers. */
#include "../include/gdt.h"
#include "../include/mem.h"
#include "../include/pit.h"
#include "../include/thread.h"

static volatile unsigned fast_stage, slow_stage;
static tcb_t *fast_task;
static int fast_tid, slow_tid;
uintptr_t __stack_chk_guard = 0x8a5f32c7u;

void terminal_writestring(const char *text) {
    while (*text) outb(*text++, 0xe9);
}

static __attribute__((noreturn)) void finish(unsigned status) {
    outl(status, 0xf4);
    for (;;) __asm__ volatile ("cli; hlt");
}

void __stack_chk_fail(void) {
    terminal_writestring("FAIL: scheduler stack guard\n");
    finish(0x11);
}

#define CHECK(expr) do { if (!(expr)) { \
    terminal_writestring("FAIL: " #expr "\n"); finish(0x11); \
} } while (0)

static void fast(void *unused) {
    (void)unused;
    fast_task = scheduler.current;
    CHECK(fast_task->tid == (unsigned)fast_tid && !slow_stage);
    fast_stage = 1;
    while (!slow_stage) __asm__ volatile ("pause");

    /* The slower worker is still CPU-bound. Only IRQ0 can bring us back. */
    uint32_t flags = irq_save();
    CHECK(flags & (1u << 9));
    CHECK(scheduler.current == fast_task && fast_task->budget > 0);
    CHECK(fast_task->period_cnt >= fast_task->t);
    CHECK(scheduler.wait_queue_size == 0);
    terminal_writestring("PASS: replenishment preempts a running lower-priority worker\n");
    fast_stage = 2;
    irq_restore(flags);
}

static void slow(void *unused) {
    (void)unused;
    uint32_t flags = irq_save();
    CHECK(flags & (1u << 9));
    CHECK(scheduler.current->tid == (unsigned)slow_tid && fast_stage == 1);
    CHECK(scheduler.wait_queue_size == 1 && scheduler.wait_queue[0] == fast_task);
    CHECK(fast_task->budget == 0);
    terminal_writestring("PASS: PIT preempts a CPU-bound worker when its budget expires\n");
    slow_stage = 1;
    irq_restore(flags);

    while (fast_stage != 2) __asm__ volatile ("pause");
    flags = irq_save();
    CHECK(flags & (1u << 9));
    CHECK(scheduler.current->tid == (unsigned)slow_tid);
    CHECK(fast_task->state == ZOMBIE && scheduler.run_queue->size == 2);
    terminal_writestring("PASS: interrupted worker resumes after higher-priority exit\n");
    uint32_t eax = 1, ecx = 2, edx = 3;
    volatile tcb_t *current = scheduler.current;
    uint32_t before = current->period_cnt;
    /* STI delays interrupt delivery until after HLT, avoiding a lost wakeup. */
    __asm__ volatile ("sti; hlt; cli" : "+a"(eax), "+c"(ecx), "+d"(edx) : : "memory", "cc");
    CHECK(current->period_cnt != before);
    CHECK(eax == 1 && ecx == 2 && edx == 3);
    terminal_writestring("PASS: hardware IRQ0 preserves interrupted registers\n");
    terminal_writestring("4/4 complete\n");
    finish(0x10);
}

void init(unsigned magic, multiboot_info_t *info) {
    irq_save();
    terminal_writestring("PIT scheduler tests (100 Hz)\n");
    CHECK(magic == 0x2badb002 && gdt_init() == 0 && mem_init(info) > 0);
    PIC_init();
    PIC_disable();
    idt_init();
    CHECK(thread_init() == 0 && scheduler_init() == 0);
    thread_args_t low = {.c = 12, .t = 40};
    thread_args_t high = {.c = 3, .t = 10};
    slow_tid = thread_create(slow, &low);
    fast_tid = thread_create(fast, &high);
    CHECK(slow_tid > 0 && fast_tid > 0);
    CHECK(pit_init(SCHEDULER_TICK_HZ) == 0);
    IRQ_clear_mask(0);
    scheduler_run();
    terminal_writestring("FAIL: scheduler returned to boot stack\n");
    finish(0x11);
}
