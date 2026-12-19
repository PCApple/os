#include "include/tests.h"
#include "tests/test_support.h"

void print_test_progress(const suite_result_t *results, unsigned count) {
    unsigned passed = 0, total = 0, failed = 0;
    if (count > 1) printk("\nTest summary\n");
    for (unsigned i = 0; i < count; ++i) {
        const suite_result_t *r = &results[i];
        passed += r->passed;
        total += r->total;
        failed += r->failed;
        if (count == 1) continue;
        printk("%s: %d/%d complete, %d failed, %d skipped", r->name,
               (int)r->passed, (int)r->total, (int)r->failed,
               (int)(r->total - r->passed - r->failed));
        if (r->aborted) printk(" (ABORTED)");
        if (r->restore_errors) printk(", %d restore errors", (int)r->restore_errors);
        printk("\n");
    }
    if (count > 1)
        printk("Total: %d failed, %d skipped, ", (int)failed, (int)(total - passed - failed));
    printk("%d/%d complete\n", (int)passed, (int)total);
}

void run_kernel_tests(void) {
    suite_result_t results[3];
    printk("Starting tests...\n");
    test_block_cache(&results[0]);
    test_fs(&results[1]);
    test_scheduler(&results[2]);
    print_test_progress(results, TEST_COUNT(results));
}

unsigned run_kernel_cases(suite_result_t *result, const kernel_test_case_t *cases,
                          int (*prepare)(void)) {
    for (unsigned i = 0; i < result->total; ++i) {
        int status = (!prepare || prepare()) ? cases[i].run() : 0;
        if (status == TEST_SKIPPED) continue;
        printk("%s: %s\n", status ? "PASS" : "FAIL", cases[i].name);
        if (status) {
            ++result->passed;
            continue;
        }
        ++result->failed;
        if (cases[i].required) {
            printk("Remaining cases SKIPPED after prerequisite failure.\n");
            break;
        }
    }
    return result->failed;
}
