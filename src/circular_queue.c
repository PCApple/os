#include "include/circular_queue.h"




int cq_init(circular_queue_t* q, size_t size){
    if (q == NULL || size == 0){
        return -1;
    }
    if (size > SIZE_MAX / sizeof(uint32_t)) {
        return -1;
    }
    uint32_t* buf = (uint32_t*)(mem_kalloc(size*sizeof(uint32_t)));
    if (buf == NULL){
        return -1;
    }
    q->buffer = buf;
    q-> head = 0;
    q-> tail = 0;
    q-> size = 0;
    q-> cap = size;
    return 0;
}
int cq_enqueue(circular_queue_t *q, uint32_t value){
    if (q == NULL){
        return -1;
    }
    if (q-> size == q-> cap){
        return -1;
    }
    q->buffer[q->head] = value;
    q->head = (q->head+1)%q->cap;
    q->size++;
    return 0;
}
int cq_dequeue(circular_queue_t *q, uint32_t* out){
    if (q == NULL || q->size == 0 || out == NULL){
        return -1;
    }
    int ret = q->buffer[q->tail];
    q->tail = (q->tail+1)% q->cap;
    q->size--;
    *out = ret;
    return 0;
}
int cq_destroy(circular_queue_t* q){
    if (q == NULL){
        return 0;
    }
    q->cap = 0;
    q->head = 0;
    q->tail = 0;
    q->size = 0;
    mem_kfree(q->buffer);
    q->buffer = 0;
    return 0;
}
