#include "include/tests.h"
#include "tests/test_support.h"

void run_kernel_tests(void) {
    printk("Starting tests...\n");
    test_block_cache();
    test_fs();
    test_scheduler();
    printk("Tests completed.\n");
}

unsigned run_kernel_cases(const kernel_test_case_t *cases, unsigned count,
                          int (*prepare)(void)) {
    unsigned failed = 0;
    for (unsigned i = 0; i < count; ++i) {
        int passed = (!prepare || prepare()) && cases[i].run();
        printk("%s: %s\n", passed ? "PASS" : "FAIL", cases[i].name);
        if (passed) continue;

        ++failed;
        if (cases[i].required) {
            printk("Remaining cases SKIPPED after prerequisite failure.\n");
            break;
        }
    }
    return failed;
}
