#ifndef HEAP_H
#define HEAP_H
#include <stdint.h>
#include "tcb.h"
#include "utils.h"
#define MAX_HEAP_SIZE 1024


typedef struct heap_node { // heap is going to be stored as a binary tree in an array, L = 2i + 1, R = 2i + 2
    tcb_t* obj;
    uint32_t prio;
} heap_node_t;
typedef struct heap {
    heap_node_t* buffer;
    uint32_t size;
    uint32_t capacity;
} heap_t;

int heap_insert(heap_t *heap, tcb_t *obj, uint32_t prio);
int heap_remove(heap_t *heap);
heap_node_t* heap_peek(heap_t* heap);
int heap_init(heap_t* heap, uint32_t capacity);
void heap_destroy(heap_t* heap);


#endif // HEAP_H
