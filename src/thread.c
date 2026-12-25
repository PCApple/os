#include "include/thread.h"
#include "include/scheduler.h"
#include "include/mem.h"
#include "include/tcb.h"
#include "include/utils.h"
#include "include/strings.h"

tcb_t * tcb_array;
uint32_t tcb_count;

int thread_init() {
  tcb_array = (tcb_t*) mem_kalloc(MAX_TASKS*sizeof(tcb_t)); // get a page to store TCBs
  memset(tcb_array, 0, MAX_TASKS*sizeof(tcb_t));
  if (!tcb_array) return -1;
  tcb_count = 0;
  return 0;
}
tcb_t* thread_get_new_tcb() {
  uint32_t flags = irq_save();
  if (tcb_count >= MAX_TASKS){
    irq_restore(flags);
    return NULL;
  }
  for (int i = 0; i < MAX_TASKS; i++){
    if (tcb_array[i].state == UNUSED){
      tcb_count++;
      tcb_array[i].state = SETUP;
      irq_restore(flags);
      return &tcb_array[i];
    }
  }
  irq_restore(flags);
  return NULL;  
}
// Creates a new thread that will execute the function `func` with the given arguments `args.args`.
// @param func the function to execute in the new thread
// @param args the arguments to pass to the function, including the period and budget, and the actual arguments to the function
// @return the thread ID of the newly created thread, or -1 on failure
int thread_create(void *func, thread_args_t *args) {
  uint32_t flags = irq_save();
  if (tcb_count >= MAX_TASKS){
    irq_restore(flags);    
    return -1;

  } 
  uint32_t c = args->c;
  uint32_t t = args->t;
  if (t >= IDLE_PRIO || c > t || c == 0 || t == 0){
    irq_restore(flags);
    return -1;
  }
  void* frame = mem_kalloc(PAGE_PAYLOAD_SIZE);
  if (frame == NULL){
    irq_restore(flags);
    return -1;
  }/* allocation failed */
  
  tcb_t* new_tcb = thread_get_new_tcb();
  if (!new_tcb){
    
    mem_kfree(frame);
    irq_restore(flags);
    return -1;
  }
  new_tcb->tid = scheduler.next_id;
  scheduler.next_id = scheduler.next_id + 1;
  if (scheduler.current) {
  new_tcb->pid =  scheduler.current->pid;
  }
  else {
    new_tcb->pid = 0; // main pid
  }
  new_tcb->state = INITIALIZED;
  new_tcb->eip = (void*) func;
  new_tcb->frame = frame;
  new_tcb->is_idle = 0;
  new_tcb->c = c;
  new_tcb->budget = c;
  new_tcb->period_cnt = -1;
  new_tcb->t = t;
  new_tcb->args = args->args;
  new_tcb->fpu_state = (uint8_t*)frame + THREAD_STACK_SIZE;
  new_tcb->esp = new_tcb->fpu_state;
  int revalue = scheduler_create_task(new_tcb, t);
  if (revalue < 0) {
    mem_kfree(frame);
    tcb_count--;
    memset(new_tcb,0,sizeof(tcb_t));
    irq_restore(flags);
    return -1;
  }
  if (args->name != NULL) {
    size_t name_len = strlen(args->name);
    size_t copy_len = name_len < THREAD_NAME_MAX - 1 ? name_len : THREAD_NAME_MAX - 1;
    memcpy(new_tcb->name, (void*) args->name, copy_len);
    new_tcb->name[copy_len] = '\0';
  } else {
    new_tcb->name[0] = '\0'; // Empty name
  }
  int ret_val = new_tcb->tid;
  irq_restore(flags);
  return ret_val;
}