#include "../include/terminal.h"
/* Diskless QEMU guest. One character per completed PIT interval. */
#include "../include/gdt.h"
#include "../include/mem.h"
#include "../include/pit.h"
#include "../include/thread.h"

static const char expected[] = "ABBCACCCABB.A...";
enum { PERIOD = sizeof(expected) - 1, CYCLES = 3 };
static volatile char marker;
static unsigned samples;
static int started;
uintptr_t __stack_chk_guard = 0x8a5f32c7u;

static void show(const char *s) {
    terminal_writestring(s);
    while (*s) outb(*s++, 0xe9);
}

static __attribute__((noreturn)) void finish(int passed) {
    outl(passed ? 0x10 : 0x11, 0xf4);
    for (;;) __asm__ volatile ("cli; hlt");
}

static void fail(const char *reason) {
    irq_save();
    show("\nFAIL: ");
    show(reason);
    show("\n");
    finish(0);
}

void __stack_chk_fail(void) {
    fail("scheduler stack guard");
}

static void worker(void *arg) {
    char letter = *(const char *)arg;
    for (;;) marker = letter;
}

void __real_scheduler_handle_tick(void);
void __wrap_scheduler_handle_tick(void) {
    /* The first IRQ advances the initial UINT32_MAX counters to release zero.
     * Sample before the real handler can switch away from this stack. */
    if (!started) {
        if (scheduler.current->t != 4) fail("first dispatch should be A");
        started = 1;
    } else {
        char ran = marker;
        if (scheduler.current->is_idle && !ran) ran = '.';
        if (!ran) fail("worker made no progress");
        unsigned slot = samples % PERIOD;
        if (!slot) show("Observed  ");
        char text[] = {ran, 0};
        show(text);
        if (ran != expected[slot]) {
            char wanted[] = {expected[slot], 0};
            show("  expected ");
            show(wanted);
            fail("incorrect dispatch order");
        }
        ++samples;
        if (slot == PERIOD - 1) show("  PASS\n");
        if (samples == CYCLES * PERIOD) {
            show("\n48/48 intervals matched across 3 cycles\n");
            finish(1);
        }
    }
    marker = 0;
    __real_scheduler_handle_tick();
}

void init(unsigned magic, multiboot_info_t *info) {
    irq_save();
    terminal_initialize();
    show("Rate-monotonic scheduling | PIT 100 Hz (10 ms ticks)\n");
    if (magic != 0x2badb002 || gdt_init() || mem_init(info) < 0) fail("boot");
    PIC_init();
    PIC_disable();
    idt_init();
    if (thread_init() || scheduler_init()) fail("scheduler initialization");

    /* Create lowest priority first. No worker yields or blocks. */
    thread_args_t tasks[] = {
        {.c = 4, .t = 16, .args = "C"},
        {.c = 2, .t = 8,  .args = "B"},
        {.c = 1, .t = 4,  .args = "A"},
    };
    for (unsigned i = 0; i < 3; ++i)
        if (thread_create(worker, &tasks[i]) < 0) fail("worker admission");

    show("Budget/period: A 1/4   B 2/8   C 4/16   . idle\n\n");
    show("Expected  ");
    show(expected);
    show("\n");
    if (pit_init(SCHEDULER_TICK_HZ)) fail("PIT initialization");
    IRQ_clear_mask(0);
    scheduler_run();
    fail("scheduler returned");
}
