#ifndef KERNEL_TEST_SUPPORT_H
#define KERNEL_TEST_SUPPORT_H

#include "../include/block_cache.h"
#include "../include/print.h"

#define TEST_COUNT(cases) (sizeof(cases) / sizeof((cases)[0]))
#define REQUIRE(condition) do { if (!(condition)) { \
    printk("FAIL line %d: %s\n", __LINE__, #condition); return 0; \
} } while (0)

typedef struct {
    const char *name;
    int (*run)(void);
    int required;  /* Skip the remaining cases if this prerequisite fails. */
} kernel_test_case_t;

enum { TEST_SKIPPED = -1 };
typedef struct {
    const char *name;
    unsigned total, passed, failed, restore_errors;
    int aborted;
} suite_result_t;

void test_block_cache(suite_result_t *result);
void test_fs(suite_result_t *result);
unsigned test_scheduler(suite_result_t *result);
void print_test_progress(const suite_result_t *results, unsigned count);

unsigned run_kernel_cases(suite_result_t *result, const kernel_test_case_t *cases,
                          int (*prepare)(void));

int test_drain_cache(uint32_t start);
int test_backup_sectors(uint8_t drive, uint32_t start, uint32_t count,
                        uint8_t *backup);
unsigned test_restore_sectors(uint8_t drive, uint32_t start, uint32_t count,
                              uint8_t *backup);

#endif
