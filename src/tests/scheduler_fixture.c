#include "scheduler_fixture.h"
#include "../include/idt.h"
#ifdef SCHEDULER_STANDALONE
#include <stdarg.h>
#include "../include/strings.h"
#define DEBUG_CONSOLE 0xe9
#define DEBUG_EXIT 0xf4
#else
extern void *__real_mem_kalloc(size_t size);
extern int __real_mem_kfree(void *address);
extern void __real_irq_handler(uint8_t number);
#endif

/* The scheduler only requests one page at a time. A small resettable pool
 * keeps allocation failure and reclamation deterministic across cases. */
static uint8_t pages[6][PAGE_SIZE] __attribute__((aligned(16)));
static uint8_t page_used[TEST_COUNT(pages)];
static unsigned allocation_fails;
static unsigned irq_number;
static int fixture_active;

extern void *int_table[];

void *__wrap_mem_kalloc(size_t size) {
#ifndef SCHEDULER_STANDALONE
    if (!fixture_active) return __real_mem_kalloc(size);
#endif
    if (allocation_fails && --allocation_fails == 0) {
        allocation_fails = 0;
        return NULL;
    }
    if (size > PAGE_PAYLOAD_SIZE) return NULL;
    for (unsigned i = 0; i < TEST_COUNT(pages); ++i) {
        if (page_used[i]) continue;
        page_used[i] = 1;
        return pages[i] + sizeof(alloc_header_t);
    }
    return NULL;
}

int __wrap_mem_kfree(void *address) {
#ifndef SCHEDULER_STANDALONE
    if (!fixture_active) return __real_mem_kfree(address);
#endif
    for (unsigned i = 0; i < TEST_COUNT(pages); ++i) {
        if (address != pages[i] + sizeof(alloc_header_t) || !page_used[i]) continue;
        page_used[i] = 0;
        return 0;
    }
    return -1;
}

void fail_allocation(unsigned nth) {
    allocation_fails = nth;
}

#ifdef SCHEDULER_STANDALONE
void printk(const char *format, ...) {
    va_list args;
    va_start(args, format);
    for (; *format; ++format) {
        if (*format != '%') {
            outb(*format, DEBUG_CONSOLE);
            continue;
        }

        char number[12];
        const char *value;
        switch (*++format) {
        case 's':
            value = va_arg(args, const char *);
            break;
        case 'd':
            itoa(number, 'd', va_arg(args, int));
            value = number;
            break;
        default:
            value = "?";
            break;
        }
        while (*value) outb(*value++, DEBUG_CONSOLE);
    }
    va_end(args);
}
#endif

uint32_t interrupt_flags(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0" : "=r"(flags) : : "memory");
    return flags;
}

#ifdef SCHEDULER_STANDALONE
void exception_handler(uint8_t number, uint32_t error) {
    printk("Unexpected processor exception %d\n", (int)number);
    (void)error;
    outl(0x12, DEBUG_EXIT);
    for (;;) __asm__ volatile ("cli; hlt");
}

#endif

void __wrap_irq_handler(uint8_t number) {
#ifndef SCHEDULER_STANDALONE
    if (!fixture_active) {
        __real_irq_handler(number);
        return;
    }
#endif
    irq_number = number;
    /* Exercise the assembly stub with a handler that uses caller-saved registers. */
    __asm__ volatile ("movl $4, %%eax; movl $5, %%ecx; movl $6, %%edx"
                      : : : "eax", "ecx", "edx");
}

int irq_preserves_registers(void) {
    uint32_t eax = 1, ecx = 2, edx = 3;

    irq_number = 0;
    __asm__ volatile ("int $0x20" : "+a"(eax), "+c"(ecx), "+d"(edx) : : "memory", "cc");
    REQUIRE(irq_number == 32);
    REQUIRE(eax == 1 && ecx == 2 && edx == 3);
    return 1;
}

int reset_scheduler_fixture(void) {
    __asm__ volatile ("cli" : : : "memory");
    memset(page_used, 0, sizeof(page_used));
    memset(&scheduler, 0, sizeof(scheduler));
    tcb_array = NULL;
    tcb_count = 0;
    allocation_fails = 0;
    return 1;
}

unsigned test_scheduler(suite_result_t *result) {
    uint32_t flags = interrupt_flags();
    __asm__ volatile ("cli" : : : "memory");
    scheduler_t saved_scheduler = scheduler;
    tcb_t *saved_tasks = tcb_array;
    uint32_t saved_task_count = tcb_count;
    idtr_t saved_idtr;
    __asm__ volatile ("sidt %0" : "=m"(saved_idtr));
    uint8_t master_mask = inb(PIC1_DATA);
    uint8_t slave_mask = inb(PIC2_DATA);
    fixture_active = 1;

    /* Real IRQ delivery stays masked. Cases drive ticks directly or enter
     * the production IRQ0 stub through a deterministic software interrupt. */
    PIC_disable();
    for (unsigned i = 0; i <= 32; ++i) {
        uintptr_t address = (uintptr_t)int_table[i];
        if (!address) continue;
        idt[i] = (idt_entry_t){
            .offset_low = address,
            .kernel_cs = KERNEL_CS,
            .attributes = INT_GATE_ATTR,
            .offset_high = address >> 16,
        };
    }
    idtr = (idtr_t){sizeof(idt) - 1, (uintptr_t)idt};
    __asm__ volatile ("lidt %0" : : "m"(idtr) : "memory");

    printk("Scheduler tests\n");
    *result = (suite_result_t){.name = "Scheduler", .total = scheduler_case_count};
    unsigned failed = run_kernel_cases(result, scheduler_cases,
                                       reset_scheduler_fixture);
    printk("Scheduler tests: %d passed, %d failed\n",
           (int)(scheduler_case_count - failed), (int)failed);
    scheduler = saved_scheduler;
    tcb_array = saved_tasks;
    tcb_count = saved_task_count;
    fixture_active = 0;
    __asm__ volatile ("lidt %0" : : "m"(saved_idtr) : "memory");
    outb(master_mask, PIC1_DATA);
    outb(slave_mask, PIC2_DATA);
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
    return failed;
}

#ifdef SCHEDULER_STANDALONE
void init(void) {
    suite_result_t result;
    unsigned failed = test_scheduler(&result);
    print_test_progress(&result, 1);
    outl(failed ? 0x11 : 0x10, DEBUG_EXIT);
    for (;;) __asm__ volatile ("cli; hlt");
}
#endif
