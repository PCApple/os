#ifndef _TESTS_H
#define _TESTS_H
/* Run once per boot, before mounting the filesystem. */
void run_kernel_tests(void);
void run_thread_fs_test(void);

#endif
