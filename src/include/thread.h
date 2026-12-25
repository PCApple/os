#ifndef __THREAD_H__
#define __THREAD_H__
#include <stdint.h>
#include "tcb.h"

typedef struct thread_args {
    uint32_t c;
    uint32_t t;
    void* args;
    const char* name; // NOTE: name can be NULL
} thread_args_t;

extern tcb_t *tcb_array;
extern uint32_t tcb_count;

// thread management
int thread_init();
tcb_t* thread_get_new_tcb();
int thread_create (void *func, thread_args_t *args);

#endif
