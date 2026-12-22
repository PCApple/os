#include "runner.h"
#include <setjmp.h>
#include <stdio.h>

static jmp_buf test_failure;

void host_test_fail(const char *file, int line, const char *expression) {
    fprintf(stderr, "  %s:%d: %s\n", file, line, expression);
    longjmp(test_failure, 1);
}

/* Keep assertion failures local to the active case. A process crash still
 * stops the run so a debugger can inspect the failing stack. */
static int run_case(void (*run)(unsigned), unsigned which, void (*prepare)(void)) {
    if (setjmp(test_failure) != 0) return 0;
    if (prepare) prepare();
    run(which);
    return 1;
}

int host_run_groups(const host_test_group_t *groups, unsigned count,
                    void (*prepare)(void)) {
    unsigned total = 0, failed = 0;
    for (unsigned g = 0; g < count; ++g) {
        for (unsigned i = 0; i < groups[g].count; ++i) {
            printf("RUN  %s [%u]\n", groups[g].name, i);
            fflush(stdout);
            int passed = run_case(groups[g].run, i, prepare);
            printf("%s %s [%u]\n", passed ? "PASS" : "FAIL", groups[g].name, i);
            ++total;
            failed += !passed;
        }
    }
    printf("%u tests: %u passed, %u failed\n", total, total - failed, failed);
    printf("%u/%u complete\n", total - failed, total);
    return failed ? 1 : 0;
}
