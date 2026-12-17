#include "include/block_cache.h"


static uint32_t next_evict_index;
static cache_block_t *cache;
static uint8_t drive_number;

cache_block_t *cache_get(uint32_t block_num){
    if (!cache) return NULL;
    for (int i = 0; i < CACHE_SIZE; i++) {
        if (cache[i].block_num == block_num && (cache[i].flag_bits & PRESENT_FLAG)) {
            return &cache[i];
        }
    }
    // block not in cache, find empty slot or evict and add
    for (int i = 0; i < CACHE_SIZE; i++) {
        if ((cache[i].flag_bits & PRESENT_FLAG) == 0) { // empty slot
            cache[i].block_num = block_num;
            cache[i].flag_bits = PRESENT_FLAG; // mark as present, not dirty, not locked
            // read block from disk into cache
            if (disk_read(drive_number, block_num, cache[i].data) != DISK_OK) {
                cache[i].flag_bits = 0;
                return NULL;
            }
            return &cache[i];
        }
    }
    // No empty slot. Evict the next unpinned block in round-robin order.
    uint32_t scanned = 0;
    while (scanned < CACHE_SIZE && (cache[next_evict_index].flag_bits & LOCKED_FLAG)) {
        next_evict_index = (next_evict_index + 1) % CACHE_SIZE;
        scanned++;
    }
    if (scanned == CACHE_SIZE) return NULL;
    if (cache[next_evict_index].flag_bits & DIRTY_FLAG) {
        if (disk_write(drive_number, cache[next_evict_index].block_num,
                       cache[next_evict_index].data) != DISK_OK) return NULL;
    }
    cache[next_evict_index].block_num = block_num;
    cache[next_evict_index].flag_bits = PRESENT_FLAG; // mark as present, not dirty, not locked
    // read block from disk into cache
    if (disk_read(drive_number, block_num, cache[next_evict_index].data) != DISK_OK) {
        cache[next_evict_index].flag_bits = 0;
        return NULL;
    }
    cache_block_t *block = &cache[next_evict_index];
    next_evict_index = (next_evict_index + 1) % CACHE_SIZE;
    return block;
}
void cache_mark_dirty(cache_block_t *block){
    if (block->flag_bits & PRESENT_FLAG) {
        block->flag_bits |= DIRTY_FLAG;
    }
}
void cache_release(cache_block_t *block){
    // nop right now, need to add logic to have proper locking and mult readers and one writer
}
void cache_flush_all(void){
    if (!cache) return;
    for (int i = 0; i < CACHE_SIZE; i++) {
        if (cache[i].flag_bits & DIRTY_FLAG && cache[i].flag_bits & PRESENT_FLAG) {
            if (disk_write(drive_number, cache[i].block_num, cache[i].data) != DISK_OK) continue;
            cache[i].flag_bits &= ~DIRTY_FLAG; // clear dirty flag
        }
    }

}
void cache_init(uint8_t drive_num){
    drive_number = drive_num;
    cache = (cache_block_t*)mem_kalloc(sizeof(cache_block_t) * CACHE_SIZE);
    if (!cache) return;
    memset(cache, 0, sizeof(cache_block_t) * CACHE_SIZE);
    next_evict_index = 0;
    for (int i = 0; i < CACHE_SIZE; i++) {
        cache[i].block_num = 0xFFFFFFFF; // invalid block number
        cache[i].flag_bits = 0; // clear all flags
    }
}
