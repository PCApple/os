#ifndef SCHEDULER_TEST_FIXTURE_H
#define SCHEDULER_TEST_FIXTURE_H

#include "../include/thread.h"
#include "../include/scheduler.h"
#include "test_support.h"

int reset_scheduler_fixture(void);
int irq_preserves_registers(void);
uint32_t interrupt_flags(void);
void fail_allocation(unsigned nth);

/* Internal entry points exercised by the scheduler tests. */
uint32_t scheduler_check_wait_queue(void);
void scheduler_thread_clean(void);

extern const kernel_test_case_t scheduler_cases[];
extern const unsigned scheduler_case_count;

#define INTERRUPT_ENABLE (1u << 9)

#endif
