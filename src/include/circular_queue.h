#include "stdint.h"
#include <stddef.h>
#include "mem.h"
typedef struct circular_queue {
    uint32_t *buffer;
    uint32_t head;
    uint32_t tail;
    uint32_t size;
    uint32_t cap;
} circular_queue_t;

int cq_init(circular_queue_t *q, size_t size);
int cq_enqueue(circular_queue_t *q, uint32_t value);
int cq_dequeue(circular_queue_t *q, uint32_t *out);
int cq_destroy(circular_queue_t *q);