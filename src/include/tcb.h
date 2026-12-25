#ifndef __TCB_H__
#define __TCB_H__
#include <stdint.h>
#define MAX_TASKS 64
#define FPU_STATE_SIZE 512
#define THREAD_STACK_SIZE (PAGE_PAYLOAD_SIZE - FPU_STATE_SIZE)
#define THREAD_NAME_MAX 16
typedef enum thread_state {
  UNUSED, // set when the thread is not in use
  SETUP,
  INITIALIZED, // set when the thread is initialized, need to create fake stack
  RUNNING, // set when the thread is running
  RUNNABLE, // set when thread is paused but mid progress
  ZOMBIE // set when the thread is terminated but not cleaned yet
  } thread_state_t;

typedef struct task_control_block {
  //ids 
  uint32_t tid; // thread id
  uint32_t pid; // parent id (not used rn)
  // state info
  thread_state_t state; 
  //rms
  uint32_t c; // budget
  uint32_t t; // period
  uint32_t budget; // REMAINING budget
  uint32_t period_cnt; // ms into current period
  uint32_t is_idle; // if set, tick will not create new tasks
  // stack
  void *frame;
  void *esp;
  void* eip;
  void* args;
  void* fpu_state;
  char name[THREAD_NAME_MAX];
  
} tcb_t;
#endif