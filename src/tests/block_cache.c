#include "../include/tests.h"
#include "test_support.h"

#define DISK_TEST_BLOCKS (CACHE_SIZE * 4 + 3)
static uint8_t saved_sectors[DISK_TEST_BLOCKS * BLOCK_SIZE];
static uint8_t sector_buffer[BLOCK_SIZE];
static uint32_t scratch_start;
#define CACHE_DRIVE 1

/* Generate original or modified test bytes for a scratch sector and byte offset. */
static uint8_t disk_pattern(unsigned index, unsigned byte, unsigned changed) {
    return (uint8_t)((index * 37 + byte * 13 + byte / 256) ^ (changed ? 0xa5 : 0));
}

/* Fill an entire sector with the selected original or modified test pattern. */
static void fill_test_sector(uint8_t *data, unsigned index, unsigned changed) {
    for (unsigned j = 0; j < BLOCK_SIZE; ++j)
        data[j] = disk_pattern(index, j, changed);
}

/* Return true only if every byte matches the expected sector pattern. */
static int sector_matches(uint8_t *data, unsigned index, unsigned changed) {
    for (unsigned j = 0; j < BLOCK_SIZE; ++j)
        if (data[j] != disk_pattern(index, j, changed)) return 0;
    return 1;
}

/* Translate a scratch-sector index to its disk address and fetch it through the cache. */
static cache_block_t *get_sector(uint32_t scratch_start, unsigned index) {
    return cache_get(scratch_start + index);
}

/* Empty the cache, seed all scratch sectors and verify the writes directly through IDE. */
static int prepare_disk(void) {
    uint8_t sector_buffer[BLOCK_SIZE];
    REQUIRE(test_drain_cache(scratch_start));
    for (unsigned i = 0; i < DISK_TEST_BLOCKS; ++i) {
        fill_test_sector(sector_buffer, i, 0);
        if ((disk_write(CACHE_DRIVE, scratch_start + i, sector_buffer) != DISK_OK) ||
            (disk_read(CACHE_DRIVE, scratch_start + i, sector_buffer) != DISK_OK) ||
            !sector_matches(sector_buffer, i, 0)) {
            printk("Disk preparation failed at scratch sector %d\n", i);
            return 0;
        }
    }
    return 1;
}

/* Release preserves dirty entries; an explicit flush persists and cleans them. */
static int kernel_hit_release(void) {
    cache_block_t *b = get_sector(scratch_start, 0);
    REQUIRE(b && b->block_num == scratch_start && b->flag_bits == PRESENT_FLAG);
    REQUIRE(sector_matches(b->data, 0, 0));
    REQUIRE(get_sector(scratch_start, 0) == b);
    cache_release(b);
    REQUIRE(b->flag_bits == PRESENT_FLAG && b->block_num == scratch_start);
    REQUIRE(get_sector(scratch_start, 0) == b);
    fill_test_sector(b->data, 0, 1);
    cache_mark_dirty(b);
    cache_mark_dirty(b);
    REQUIRE(b->flag_bits == (PRESENT_FLAG | DIRTY_FLAG));
    cache_release(b);
    cache_release(b);
    REQUIRE(b->flag_bits == (PRESENT_FLAG | DIRTY_FLAG));
    REQUIRE(b->block_num == scratch_start);
    REQUIRE(get_sector(scratch_start, 0) == b && sector_matches(b->data, 0, 1));
    REQUIRE(disk_read(CACHE_DRIVE, scratch_start, sector_buffer) == DISK_OK);
    REQUIRE(sector_matches(sector_buffer, 0, 0));
    cache_flush_all();
    REQUIRE(b->flag_bits == PRESENT_FLAG);
    REQUIRE(get_sector(scratch_start, 0) == b && sector_matches(b->data, 0, 1));
    REQUIRE(disk_read(CACHE_DRIVE, scratch_start, sector_buffer) == DISK_OK);
    REQUIRE(sector_matches(sector_buffer, 0, 1));
    REQUIRE(test_drain_cache(scratch_start));
    b = get_sector(scratch_start, 0);
    REQUIRE(b && b->flag_bits == PRESENT_FLAG && sector_matches(b->data, 0, 1));
    cache_release(b);
    REQUIRE(get_sector(scratch_start, 0) == b && b->flag_bits == PRESENT_FLAG);
    return 1;
}

/* Check mixed/repeated flushes preserve entries and persist full sectors for reload. */
static int kernel_flush(void) {
    cache_block_t *slots[CACHE_SIZE];
    cache_flush_all();
    for (unsigned i = 0; i < CACHE_SIZE; ++i) {
        slots[i] = get_sector(scratch_start, i);
        REQUIRE(slots[i] && sector_matches(slots[i]->data, i, 0));
        if (i % 2 == 0) {
            fill_test_sector(slots[i]->data, i, 1);
            cache_mark_dirty(slots[i]);
        }
    }
    cache_flush_all();
    cache_flush_all();
    for (unsigned i = 0; i < CACHE_SIZE; ++i) {
        REQUIRE(get_sector(scratch_start, i) == slots[i] && slots[i]->flag_bits == PRESENT_FLAG);
        REQUIRE(sector_matches(slots[i]->data, i, i % 2 == 0));
        REQUIRE((disk_read(CACHE_DRIVE, scratch_start + i, sector_buffer) == DISK_OK));
        REQUIRE(sector_matches(sector_buffer, i, i % 2 == 0));
        cache_release(slots[i]);
        cache_block_t *b = get_sector(scratch_start, i);
        REQUIRE(b && sector_matches(b->data, i, i % 2 == 0));
        cache_release(b);
    }
    REQUIRE(test_drain_cache(scratch_start));
    for (unsigned i = 0; i < CACHE_SIZE; ++i) {
        cache_block_t *b = get_sector(scratch_start, i);
        REQUIRE(b && b->flag_bits == PRESENT_FLAG);
        REQUIRE(sector_matches(b->data, i, i % 2 == 0));
    }
    return 1;
}

/* Force dirty eviction across multiple cycles and verify writeback through direct IDE reads. */
static int kernel_eviction(void) {
    for (unsigned i = 0; i < DISK_TEST_BLOCKS; ++i) {
        cache_block_t *b = get_sector(scratch_start, i);
        REQUIRE(b && b->block_num == scratch_start + i);
        REQUIRE(b->flag_bits == PRESENT_FLAG && sector_matches(b->data, i, 0));
        fill_test_sector(b->data, i, 1);
        cache_mark_dirty(b);
    }
    /* Verify evicted dirty sectors before flushing the remaining entries. */
    for (unsigned i = 0; i < DISK_TEST_BLOCKS - CACHE_SIZE; ++i) {
        REQUIRE((disk_read(CACHE_DRIVE, scratch_start + i, sector_buffer) == DISK_OK) && sector_matches(sector_buffer, i, 1));
    }
    cache_flush_all();
    for (unsigned i = 0; i < DISK_TEST_BLOCKS; ++i) {
        REQUIRE((disk_read(CACHE_DRIVE, scratch_start + i, sector_buffer) == DISK_OK) && sector_matches(sector_buffer, i, 1));
        cache_block_t *b = get_sector(scratch_start, i);
        REQUIRE(b && b->block_num == scratch_start + i);
        REQUIRE(sector_matches(b->data, i, 1));
    }
    return 1;
}

/* Empty slots are distinct; released entries remain until round-robin eviction. */
static int kernel_empty_slot(void) {
    cache_block_t *slots[CACHE_SIZE];
    for (unsigned i = 0; i < CACHE_SIZE; ++i) {
        slots[i] = get_sector(scratch_start, i);
        REQUIRE(slots[i] && sector_matches(slots[i]->data, i, 0));
        for (unsigned j = 0; j < i; ++j) REQUIRE(slots[i] != slots[j]);
    }
    cache_release(slots[CACHE_SIZE / 2]);
    REQUIRE(slots[CACHE_SIZE / 2]->flag_bits == PRESENT_FLAG);
    REQUIRE(get_sector(scratch_start, CACHE_SIZE / 2) == slots[CACHE_SIZE / 2]);
    REQUIRE(get_sector(scratch_start, 0) == slots[0]);
    cache_block_t *first = get_sector(scratch_start, CACHE_SIZE);
    REQUIRE(first && first->block_num == scratch_start + CACHE_SIZE);
    REQUIRE(first->flag_bits == PRESENT_FLAG);
    REQUIRE(sector_matches(first->data, CACHE_SIZE, 0));
    unsigned victim = 0;
    while (victim < CACHE_SIZE && slots[victim] != first) ++victim;
    REQUIRE(victim < CACHE_SIZE);
    for (unsigned i = CACHE_SIZE + 1; i < DISK_TEST_BLOCKS; ++i) {
        cache_block_t *b = get_sector(scratch_start, i);
        REQUIRE(b && b == slots[(victim + i - CACHE_SIZE) % CACHE_SIZE]);
        REQUIRE(b->block_num == scratch_start + i && b->flag_bits == PRESENT_FLAG);
        REQUIRE(sector_matches(b->data, i, 0));
    }
    for (unsigned i = 0; i < DISK_TEST_BLOCKS; ++i)
        REQUIRE((disk_read(CACHE_DRIVE, scratch_start + i, sector_buffer) == DISK_OK) && sector_matches(sector_buffer, i, 0));
    return 1;
}

/* Verify multi-sector transfers and an explicit device flush through real IDE. */
static int kernel_disk_interface(void) {
    static uint8_t buffer[3 * BLOCK_SIZE];
    for (unsigned i = 0; i < 3; ++i) fill_test_sector(buffer + i * BLOCK_SIZE, i, 1);
    REQUIRE(disk_write_sectors(CACHE_DRIVE, scratch_start, 3, buffer) == DISK_OK);
    REQUIRE(disk_flush(CACHE_DRIVE) == DISK_OK);
    for (unsigned i = 0; i < 3; ++i) fill_sector(buffer + i * BLOCK_SIZE, 0);
    REQUIRE(disk_read_sectors(CACHE_DRIVE, scratch_start, 3, buffer) == DISK_OK);
    for (unsigned i = 0; i < 3; ++i)
        REQUIRE(sector_matches(buffer + i * BLOCK_SIZE, i, 1));
    return 1;
}

/* Back up the scratch range, run kernel tests, then restore and verify the original data. */
void test_block_cache(suite_result_t *result) {
    static const kernel_test_case_t cases[] = {
        {"hit, release retention, flush and reload", kernel_hit_release},
        {"mixed and repeated flush", kernel_flush},
        {"dirty eviction and wraparound", kernel_eviction},
        {"empty slots, release retention and clean round-robin eviction", kernel_empty_slot},
        {"multi-sector disk interface", kernel_disk_interface},
    };
    *result = (suite_result_t){.name = "Disk cache", .total = TEST_COUNT(cases)};
    disk_info_t info;
    if (disk_get_info(CACHE_DRIVE, &info) != DISK_OK ||
        info.sector_count <= DISK_TEST_BLOCKS) {
        printk("Disk cache tests SKIPPED: ATA drive 1 is missing or too small.\n");
        return;
    }
    scratch_start = info.sector_count - DISK_TEST_BLOCKS;
    printk("Disk cache tests: drive 1, sectors %d through %d\n",
           scratch_start, info.sector_count - 1);
    cache_flush_all();
    if (!test_backup_sectors(CACHE_DRIVE, scratch_start, DISK_TEST_BLOCKS,
                             saved_sectors)) {
        result->aborted = 1;
        printk("Disk cache tests ABORTED: backup read failed.\n");
        return;
    }
    unsigned failed = run_kernel_cases(result, cases, prepare_disk);
    /* Finish cache writes before restoring; leave no stale scratch entries. */
    unsigned restore_failed = !test_drain_cache(scratch_start);
    restore_failed += test_restore_sectors(CACHE_DRIVE, scratch_start,
                                           DISK_TEST_BLOCKS, saved_sectors);
    result->restore_errors = restore_failed;
    printk("Disk cache tests: %d failed; restore errors: %d\n", failed, restore_failed);
}
