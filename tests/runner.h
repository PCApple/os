#ifndef HOST_TEST_RUNNER_H
#define HOST_TEST_RUNNER_H

typedef struct {
    const char *name;
    void (*run)(unsigned);
    unsigned count;
} host_test_group_t;

#define HOST_TEST_COUNT(groups) (sizeof(groups) / sizeof((groups)[0]))
#define CHECK(expr) do { if (!(expr)) host_test_fail(__FILE__, __LINE__, #expr); } while (0)

void host_test_fail(const char *file, int line, const char *expression);
int host_run_groups(const host_test_group_t *groups, unsigned count,
                    void (*prepare)(void));

#endif
