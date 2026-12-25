#include "include/scheduler.h"
#include "include/terminal.h"
#include "include/thread.h"
#include "include/mem.h"
#include "include/utils.h"
#include "include/pic.h"

scheduler_t scheduler;


// switches to the new stack
// @param the address of the old stack pointer
// @param the new stack pointer
extern void context_switch(void** old_sp, void* new_sp, void* old_fpu, void* new_fpu);
extern void first_context_switch(void* new_sp, void* new_fpu);




int scheduler_get_idx_by_tid(uint32_t tid) {
    for (int i = 0; i < scheduler.run_queue->size; i++) {
        heap_node_t *node = &scheduler.run_queue->buffer[i];
        tcb_t *tcb = (tcb_t *)node->obj;
        if (tcb->tid == tid) {
            return i;
        }
    }
    return -1;
}
//finds the next runnable task
// @return the index of the next runnable task in the prio queue, -1 if fail
int scheduler_find_next() {
    if (!scheduler.run_queue) return -1;
    heap_node_t *root = heap_peek(scheduler.run_queue);
    if (!root) return -1;
    tcb_t *min_tcb = root->obj;
    if (min_tcb == NULL) {
        return -1;
    }
    if ((min_tcb->state == RUNNABLE || min_tcb->state == INITIALIZED || min_tcb->state == RUNNING) && min_tcb->budget > 0) {
        return 0;
    }
    return -2;
}
//testing harmonic
//@param t the period of the new task
// @return 0 if harmonic, -1 if not
int scheduler_test_harmonic(uint32_t t) {
    if (t == 0) return -1;

    for (int i = -1; i < (int)(scheduler.run_queue->size + scheduler.wait_queue_size); i++)
    {
        uint32_t t_i;
        if (i == -1) {
            t_i = t;
        }
        else if (i < scheduler.run_queue->size) {
            heap_node_t *node = &scheduler.run_queue->buffer[i];
            tcb_t *tcb = (tcb_t *)node->obj;
            if (tcb->is_idle) continue;
            t_i = tcb->t;
        } else {
            tcb_t *tcb = scheduler.wait_queue[i - scheduler.run_queue->size];
            if (tcb->is_idle) continue;
            t_i = tcb->t;
        }
        for (int j = i + 1; j < (int)(scheduler.run_queue->size + scheduler.wait_queue_size); j++)
        {
            if (j < scheduler.run_queue->size) {

                heap_node_t *node = &scheduler.run_queue->buffer[j];
                tcb_t *tcb = (tcb_t *)node->obj;
                if (tcb->is_idle) continue;
                uint32_t t_j = tcb->t;
                if (t_j % t_i != 0 && t_i % t_j != 0) {
                    return -1;
                }
            } else {
                tcb_t *tcb = scheduler.wait_queue[j - scheduler.run_queue->size];
                if (tcb->is_idle) continue;
                uint32_t t_j = tcb->t;
                if (t_j % t_i != 0 && t_i % t_j != 0) {
                    return -1;
                }
            }
        }
    }
    return 0;
        
}
// TODO: need to check if harmonic
// will test if a task is schedulable
// @param c the computation time of the task
// @param t the period of the task
// @return 0 if schedulable, -1 if not
int scheduler_test_utilization(uint32_t c, uint32_t t) {
    if (t == 0 || c == 0 || c > t){
        return -1;
    }
    double utilization = (double)c / (double)t;
    int valid_threads = 0;
    for (int i = 0; i < scheduler.run_queue->size; i++) {
        heap_node_t *node = &scheduler.run_queue->buffer[i];
        tcb_t *tcb = (tcb_t *)node->obj;
        if (!tcb->is_idle){
            utilization += (double)tcb->c / (double)tcb->t;
            valid_threads++;
        }
    }
    for (int i = 0; i < scheduler.wait_queue_size; i++) {
        tcb_t *tcb = scheduler.wait_queue[i];
        if (!tcb->is_idle){
            utilization += (double)tcb->c / (double)tcb->t;
            valid_threads++;
        }
    }
    int idx = valid_threads;
    if ( idx > MAX_TASKS-1) {
        idx = MAX_TASKS-1;
    }
    double rms_lookup = rms_utilization_table[idx];
    if (utilization > rms_lookup) {
        if (utilization > 1.0) {
            return -1; // not schedulable
        }
        return scheduler_test_harmonic(t); // check if harmonic
    }
    return 0; // schedulable
}

// A new worker can outrank the running thread before its next tick.
// Move the selected node to the root, shifting its ancestors down one
// level. Both child subtrees remain heaps for heap_remove to sift down.
static void remove_running_task(unsigned index) {
    heap_t *queue = scheduler.run_queue;
    heap_node_t running = queue->buffer[index];
    while (index > 0) {
        unsigned parent = (index - 1) / 2;
        queue->buffer[index] = queue->buffer[parent];
        index = parent;
    }
    queue->buffer[0] = running;
    heap_remove(queue);
}

// cleans up zombie threads
void scheduler_thread_clean(){
    for (int i = 0; i < scheduler.zombie_queue_size; i++) {
        tcb_t* tcb = scheduler.zombie_queue[i];
        memset(tcb->frame, 0, PAGE_PAYLOAD_SIZE);
        mem_kfree(tcb->frame);
        memset(tcb, 0, sizeof(tcb_t));
        tcb_count--;
    }
    scheduler.zombie_queue_size = 0;
}
// cleans up and zombie threads AND THEN sets the current thread to zombie(it wont be cleared until the next context switch), then preempts
void scheduler_thread_exit(){
    __asm__ volatile ("cli" ::: "memory");
    tcb_t* curr = scheduler.current;
    scheduler_thread_clean();
    curr->state = ZOMBIE;
    int idx = scheduler_get_idx_by_tid(curr->tid);
    if (idx < 0) __builtin_trap();
    remove_running_task(idx);
    scheduler.zombie_queue[scheduler.zombie_queue_size] = curr;
    scheduler.zombie_queue_size++;
    scheduler_preempt();
}
void thread_stub(void* eip, void* args){
    __asm__ volatile ("sti" ::: "memory");
    ((void (*)(void*))eip)(args);
    scheduler_thread_exit();
}
// initializes the stack for a task
int scheduler_init_stack(tcb_t* task) {
    memset(task->fpu_state, 0, FPU_STATE_SIZE);
    *(uint16_t*)task->fpu_state = 0x037F;
    *(uint32_t*)((uint8_t*)task->fpu_state + 24) = 0x1F80;
    uint32_t* esp = task->esp;
    *--esp = (uint32_t)task->tid; // tid, mostly for debugging and padding for alignment
    *--esp = (uint32_t)scheduler_thread_exit;
    *--esp = (uint32_t)task->args;
    *--esp = (uint32_t)task->eip; // will call into this
    *--esp = 0;                    // fake INITIAL ebp
    uint32_t saved_ebp = (uint32_t) esp; 
    *--esp = (uint32_t)thread_stub; // this is where it will start
    *--esp = saved_ebp; // fake ebp for thread_stub
    *--esp = 0; // fake ebx
    *--esp = 0; // fake esi
    *--esp = 0; // fake edi
    task->esp = esp;
    return 0;
}
int scheduler_preempt(){
    uint32_t flags = irq_save();
    tcb_t *current;
    int next_idx;
    current = scheduler.current;
    next_idx = scheduler_find_next();
    if (next_idx == -1) {
        irq_restore(flags);
        return -1;
    }
    if (next_idx == -2) { // no other runnable task
        irq_restore(flags);
        return 0;
    }
    if (scheduler.current == scheduler.run_queue->buffer[next_idx].obj) // if its the same task, no need to switch
    {
        irq_restore(flags);
        return 0;
    }
    tcb_t *next = scheduler.run_queue->buffer[next_idx].obj;
    if (next == NULL) {
        irq_restore(flags);
        return -1;
    }
    if (next->state == INITIALIZED){
        scheduler_init_stack(next);
    }
    scheduler_context_switch(current, next);
    irq_restore(flags);
    return 0;
}
void scheduler_context_switch(tcb_t *prev, tcb_t *next) {
    uint32_t flags = irq_save();
    if (prev != NULL && prev->state == RUNNING) prev->state = RUNNABLE;
    next->state = RUNNING;
    scheduler.current = next;
    //terminal_writestring("CS: ");
    // terminal_writestring(prev_buf);
    // terminal_writestring(" to ");
    // terminal_writestring(next_buf);
    // terminal_writestring(" S: ");
    // terminal_writestring(period_buf);
    // terminal_writestring(" |||");



    //get_esp(&prev->esp);
    if (scheduler.has_switched == 0) {
        scheduler.has_switched = 1;
        first_context_switch(next->esp, next->fpu_state);
    }
    else {
        context_switch(&prev->esp, next->esp, prev->fpu_state, next->fpu_state);
    }
    irq_restore(flags);
}

// adds task to heap
// @param task tcb of task, needs to be initialized
// @param prio priority of the task, set it to the period
// @return 0 if success, -1 if fail because either too many tasks or not schedulable
int scheduler_create_task(tcb_t* task, uint32_t prio) {
    uint32_t flags = irq_save();
    if (!scheduler.run_queue || scheduler.run_queue->size + scheduler.wait_queue_size >= scheduler.run_queue->capacity) {
        irq_restore(flags);
        return -1; // too many tasks
    }
    int is_schedulable = scheduler_test_utilization(task->c, task->t);
    if (is_schedulable < 0) {
        irq_restore(flags);
        return -1; // not schedulable
    }
    int result = heap_insert(scheduler.run_queue, task, prio);
    irq_restore(flags);
    return result;
}
uint32_t scheduler_check_wait_queue(){
    uint32_t write_idx = 0;
    for (int read_idx = 0; read_idx < scheduler.wait_queue_size; read_idx++) {
        tcb_t* tcb = scheduler.wait_queue[read_idx];
        tcb->period_cnt++;
        if (tcb->period_cnt % tcb->t == 0 &&
            heap_insert(scheduler.run_queue, tcb, tcb->t) == 0) {
            tcb->budget = tcb->c;
        }
        else {
            scheduler.wait_queue[write_idx++] = tcb;
        }
    }
    for (int i = write_idx; i < MAX_TASKS; i++) {
        scheduler.wait_queue[i] = NULL;
    }
    scheduler.wait_queue_size = write_idx;
    return write_idx;
}

// called when irq0 is triggered. Will handle timer ticks
void scheduler_handle_tick(void) {
    heap_t *queue = scheduler.run_queue;
    unsigned expired = queue->size;
    for (unsigned i = 0; i < queue->size; ++i) {
        tcb_t *task = queue->buffer[i].obj;
        ++task->period_cnt;
        if (task->period_cnt % task->t == 0) {
            task->budget = task->c;
        } else if (task == scheduler.current && !task->is_idle && task->budget) {
            if (--task->budget == 0) expired = i;
        }
    }

    // Remove before wakeups reorder the heap. Only old waiters advance this tick.
    tcb_t *waiting = NULL;
    if (expired < queue->size) {
        waiting = queue->buffer[expired].obj;
        remove_running_task(expired);
    }
    scheduler_check_wait_queue();
    if (waiting) scheduler.wait_queue[scheduler.wait_queue_size++] = waiting;
    pic_send_eoi(0);
    //__asm__ volatile ("sti");
    scheduler_preempt();
}
// default behavior if no tasks are running
void scheduler_busy_run(void* args){
    while (1) {
        uint32_t flags = irq_save();
        if (scheduler.zombie_queue_size > 0) {
            scheduler_thread_clean();
        }
        irq_restore(flags);
        __asm__ volatile ("hlt" ::: "memory");
    }
}
int scheduler_init(){
    scheduler = (scheduler_t){.next_id = 1};
    scheduler.run_queue = mem_kalloc(sizeof(heap_t));
    if (!scheduler.run_queue) return -1;
    if (heap_init(scheduler.run_queue, MAX_TASKS) < 0) goto fail_queue;

    tcb_t *idle = thread_get_new_tcb();
    if (!idle) goto fail_buffer;
    void *frame = mem_kalloc(PAGE_PAYLOAD_SIZE);
    if (!frame) goto fail_idle;
    idle->is_idle = 1;
    idle->tid = 0;
    idle->pid = 0; // main pid
    idle->c = 1;
    idle->t = IDLE_PRIO;
    idle->budget = IDLE_PRIO;
    idle->period_cnt = -1;
    idle->eip = (void*) scheduler_busy_run;
    idle->fpu_state = (uint8_t*)frame + THREAD_STACK_SIZE;
    idle->esp = idle->fpu_state;
    idle->frame = frame;
    memcpy(idle->name, "idle", sizeof("idle"));
    if (scheduler_init_stack(idle) < 0 || scheduler_create_task(idle, idle->t) < 0) {
        mem_kfree(frame);
        goto fail_idle;
    }
    idle->state = RUNNABLE;
    scheduler.current = NULL;
    return 0;

fail_idle:
    memset(idle, 0, sizeof(*idle));
    --tcb_count;
fail_buffer:
    heap_destroy(scheduler.run_queue);
fail_queue:
    mem_kfree(scheduler.run_queue);
    scheduler.run_queue = NULL;
    return -1;
}
void scheduler_run() {
    __asm__ volatile ("cli" ::: "memory");
    scheduler_preempt();
   __asm__ volatile ("sti" ::: "memory");
}

int scheduler_print_running_threads() {
    uint32_t flags = irq_save();
    terminal_writestring("Running threads:\n");
    for (int i = 0; i < scheduler.run_queue->size + scheduler.wait_queue_size + scheduler.zombie_queue_size; i++)
    {
        if (i < scheduler.run_queue->size) {
            heap_node_t *node = &scheduler.run_queue->buffer[i];
            tcb_t *tcb = (tcb_t *)node->obj;
            terminal_writestring("Thread ID: ");
            terminal_write_hex(tcb->tid);
            terminal_writestring(", State: ");
            switch (tcb->state) {
                case INITIALIZED:
                    terminal_writestring("INITIALIZED");
                    break;
                case RUNNABLE:
                    terminal_writestring("RUNNABLE");
                    break;
                case RUNNING:
                    terminal_writestring("RUNNING");
                    break;
                case ZOMBIE:
                    terminal_writestring("ZOMBIE");
                    break;
                default:
                    terminal_writestring("UNKNOWN");
                    break;
            }
            terminal_writestring(", Name: ");
            if (tcb->name[0] != '\0') {
                terminal_writestring(tcb->name);
            } else {
                terminal_writestring("N/A");
            }
            terminal_putchar('\n');
        } else if (i < scheduler.run_queue->size + scheduler.wait_queue_size) {
            tcb_t *tcb = scheduler.wait_queue[i - scheduler.run_queue->size];
            terminal_writestring("Thread ID: ");
            terminal_write_hex(tcb->tid);
            terminal_writestring(", State: WAITING\n");
            terminal_writestring(", Name: ");
            if (tcb->name[0] != '\0') {
                terminal_writestring(tcb->name);
            } else {
                terminal_writestring("N/A");
            }
            terminal_putchar('\n');
        } else {
            tcb_t *tcb = scheduler.zombie_queue[i - scheduler.run_queue->size - scheduler.wait_queue_size];
            terminal_writestring("Thread ID: ");
            terminal_write_hex(tcb->tid);
            terminal_writestring(", State: ZOMBIE\n");
            terminal_writestring(", Name: ");
            if (tcb->name[0] != '\0') {
                terminal_writestring(tcb->name);
            } else {
                terminal_writestring("N/A");
            }
            terminal_putchar('\n');
        }
    }
    irq_restore(flags);
    return 0;
}


