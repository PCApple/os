#include "test_support.h"

/* Read enough distinct sectors to collect every slot before invalidating any.
 * Clearing a slot early would let a later read reuse it and miss other slots. */
int test_drain_cache(uint32_t start) {
    cache_block_t *slots[2 * CACHE_SIZE];
    cache_flush_all();
    for (unsigned i = 0; i < 2 * CACHE_SIZE; ++i) {
        slots[i] = cache_get(start + i);
        REQUIRE(slots[i]);
        REQUIRE(!(slots[i]->flag_bits & (DIRTY_FLAG | LOCKED_FLAG)));
    }
    for (unsigned i = 0; i < 2 * CACHE_SIZE; ++i) {
        slots[i]->flag_bits = 0;
        slots[i]->block_num = UINT32_MAX;
    }
    return 1;
}

int test_backup_sectors(uint8_t drive, uint32_t start, uint32_t count,
                        uint8_t *backup) {
    for (uint32_t i = 0; i < count; ++i) {
        if (disk_read(drive, start + i, backup + i * BLOCK_SIZE) != DISK_OK)
            return 0;
    }
    return 1;
}

unsigned test_restore_sectors(uint8_t drive, uint32_t start, uint32_t count,
                              uint8_t *backup) {
    uint8_t verify[BLOCK_SIZE];
    unsigned failed = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t *saved = backup + i * BLOCK_SIZE;
        if (disk_write(drive, start + i, saved) != DISK_OK ||
            disk_read(drive, start + i, verify) != DISK_OK ||
            memcmp(saved, verify, BLOCK_SIZE) != 0)
            ++failed;
    }
    return failed;
}
