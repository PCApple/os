#include "../include/tests.h"
#include "test_support.h"
#include "../include/fs.h"

static uint8_t sector_buffer[BLOCK_SIZE];

/* Filesystem tests run once per boot, before any other fs_init call.
 * Formatting changes sectors 0 through data_start. Back up that range plus
 * enough data sectors for directory growth, and restore even on failure.
 */
#define FS_TEST_DRIVE 1
#define FS_BACKUP_MAX_BLOCKS 4096 /* Limit the backup to 2 MiB. */
static superblock_t expected_sb;
static uint32_t fs_backup_blocks;
/* Root, ten direct blocks, one indirect pointer block, one indirect data block,
 * and a spare sector beyond all data touched by the creation tests. */
#define FS_CREATE_BACKUP_DATA_BLOCKS (N_DIRECT_POINTERS + 4)

static int fs_layout_matches(void);

/* Read persisted metadata independently of the filesystem lookup helpers. */
static int fs_test_read_inode(uint32_t index, inode_t *result) {
    REQUIRE(disk_read(FS_TEST_DRIVE, expected_sb.inode_start + index / INODES_PER_BLOCK,
                      sector_buffer) == DISK_OK);
    *result = ((inode_t *)sector_buffer)[index % INODES_PER_BLOCK];
    return 1;
}

static int fs_test_bitmap(uint32_t start, uint32_t index, int used) {
    REQUIRE(disk_read(FS_TEST_DRIVE, start + index / (BLOCK_SIZE * 8),
                      sector_buffer) == DISK_OK);
    uint32_t bit = index % (BLOCK_SIZE * 8);
    REQUIRE(((sector_buffer[bit / 8] >> (bit % 8)) & 1) == used);
    return 1;
}

/* Verify an appended entry, its allocation bit, and the complete empty inode.
 * These tests grow into single indirection; double indirection needs a much
 * larger inode fixture than the bounded disk backup used by this suite. */
static int fs_test_created_entry(uint32_t slot, const char *name, uint32_t index) {
    inode_t root;
    REQUIRE(fs_test_read_inode(0, &root));
    uint32_t logical = slot / ENTRIES_PER_DIR_BLOCK;
    uint32_t data;
    if (logical < N_DIRECT_POINTERS) {
        data = root.location.direct_pointers[logical];
    } else {
        REQUIRE(root.location.indirect_pointer[0]);
        REQUIRE(fs_test_bitmap(expected_sb.block_bitmap_start,
                               root.location.indirect_pointer[0], 1));
        REQUIRE(disk_read(FS_TEST_DRIVE, root.location.indirect_pointer[0],
                          sector_buffer) == DISK_OK);
        data = ((uint32_t *)sector_buffer)[logical - N_DIRECT_POINTERS];
    }
    REQUIRE(data >= expected_sb.data_start && data < fs_backup_blocks - 1);
    REQUIRE(fs_test_bitmap(expected_sb.block_bitmap_start, data, 1));
    REQUIRE(disk_read(FS_TEST_DRIVE, data, sector_buffer) == DISK_OK);
    dir_entry_t *entry = &((dir_entry_t *)sector_buffer)[slot % ENTRIES_PER_DIR_BLOCK];
    REQUIRE(strcmp(entry->filename, name) == 0);
    REQUIRE(entry->inode_index == index);
    REQUIRE(fs_test_bitmap(expected_sb.inode_bitmap_start, index, 1));
    inode_t actual, expected = {0};
    expected.type = FILE_TYPE_FILE;
    REQUIRE(fs_test_read_inode(index, &actual));
    REQUIRE(memcmp(&actual, &expected, sizeof(actual)) == 0);
    return 1;
}

static int fs_test_counts(uint32_t files, uint32_t blocks) {
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, sector_buffer) == DISK_OK);
    superblock_t *sb = (superblock_t *)sector_buffer;
    REQUIRE(sb->free_inodes == expected_sb.free_inodes - files);
    REQUIRE(sb->free_blocks == expected_sb.free_blocks - blocks);
    inode_t root;
    REQUIRE(fs_test_read_inode(0, &root));
    REQUIRE(root.type == FILE_TYPE_DIRECTORY);
    REQUIRE(root.size == (files + 2) * sizeof(dir_entry_t));
    return 1;
}

/* Include the maximum-length name and verify writes after cache invalidation. */
static int kernel_fs_create(void) {
    REQUIRE(fs_format(FS_TEST_DRIVE) == 0);
    REQUIRE(fs_create("/hello") == 0);
    char path[MAX_FILENAME_LEN + 2];
    path[0] = '/';
    for (unsigned i = 1; i <= MAX_FILENAME_LEN; ++i) path[i] = 'x';
    path[MAX_FILENAME_LEN + 1] = '\0';
    REQUIRE(fs_create(path) == 0);
    REQUIRE(test_drain_cache(0));
    REQUIRE(fs_test_created_entry(2, "hello", 1));
    REQUIRE(fs_test_created_entry(3, path + 1, 2));
    REQUIRE(fs_test_counts(2, 0));
    return 1;
}

/* Invalid inputs must not consume an inode or alter formatted metadata. */
static int kernel_fs_create_invalid(void) {
    static const char *paths[] = {
        NULL, "", "relative", "/", "/trailing/", "/missing/child",
        "//child", "/.", "/.."
    };
    REQUIRE(fs_format(FS_TEST_DRIVE) == 0);
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
        REQUIRE(fs_create(paths[i]) == -1);
    char long_name[MAX_FILENAME_LEN + 3];
    long_name[0] = '/';
    for (unsigned i = 1; i <= MAX_FILENAME_LEN + 1; ++i) long_name[i] = 'x';
    long_name[MAX_FILENAME_LEN + 2] = '\0';
    REQUIRE(fs_create(long_name) == -1);
    REQUIRE(fs_flush() == 0);
    REQUIRE(fs_layout_matches());
    return 1;
}

static int kernel_fs_create_duplicate(void) {
    REQUIRE(fs_format(FS_TEST_DRIVE) == 0);
    REQUIRE(fs_create("/file") == 0);
    REQUIRE(fs_create("/file") == -1);
    REQUIRE(fs_create("/file/child") == -1);
    REQUIRE(fs_flush() == 0);
    REQUIRE(fs_test_created_entry(2, "file", 1));
    REQUIRE(fs_test_counts(1, 0));
    return 1;
}

/* Create enough real files to cross a directory block boundary, then verify
 * every persisted entry. Reaching single indirection also exercises inode
 * allocations past half of the available inode table. */
static int fs_test_create_growth(uint32_t files, uint32_t extra_blocks) {
    if (expected_sb.free_inodes < files || expected_sb.free_blocks < extra_blocks) {
        printk("fs_create growth SKIPPED: disk has too few inodes or data blocks.\n");
        return TEST_SKIPPED;
    }
    REQUIRE(fs_format(FS_TEST_DRIVE) == 0);
    char path[MAX_FILENAME_LEN + 2];
    path[0] = '/';
    path[1] = 'f';
    for (uint32_t i = 0; i < files; ++i) {
        itoa(path + 2, 'd', i);
        REQUIRE(fs_create(path) == 0);
    }
    REQUIRE(test_drain_cache(0));
    for (uint32_t i = 0; i < files; ++i) {
        itoa(path + 2, 'd', i);
        REQUIRE(fs_test_created_entry(i + 2, path + 1, i + 1));
    }
    REQUIRE(fs_test_counts(files, extra_blocks));
    return 1;
}

static int kernel_fs_create_direct_growth(void) {
    return fs_test_create_growth(ENTRIES_PER_DIR_BLOCK - 1, 1);
}

static int kernel_fs_create_indirect_growth(void) {
    return fs_test_create_growth(N_DIRECT_POINTERS * ENTRIES_PER_DIR_BLOCK - 1,
                                 N_DIRECT_POINTERS + 1);
}

/* Force allocation exhaustion without changing sectors outside the backup.
 * A full root block requires a new data block; failure must return the newly
 * allocated inode to the bitmap and preserve existing directory contents. */
static int kernel_fs_create_exhaustion(void) {
    uint32_t files = ENTRIES_PER_DIR_BLOCK - 2;
    if (expected_sb.free_inodes <= files) {
        printk("fs_create exhaustion SKIPPED: disk has too few inodes.\n");
        return TEST_SKIPPED;
    }
    REQUIRE(fs_test_create_growth(files, 0));
    cache_block_t *block = cache_get(0);
    REQUIRE(block);
    ((superblock_t *)block->data)->free_inodes = 0;
    cache_mark_dirty(block);
    cache_release(block);
    REQUIRE(fs_create("/no_inode") == -1);
    block = cache_get(0);
    REQUIRE(block);
    ((superblock_t *)block->data)->free_inodes = expected_sb.free_inodes - files;
    ((superblock_t *)block->data)->free_blocks = 0;
    cache_mark_dirty(block);
    cache_release(block);
    REQUIRE(fs_create("/no_block") == -1);
    REQUIRE(fs_flush() == 0);
    REQUIRE(fs_test_bitmap(expected_sb.inode_bitmap_start, files + 1, 0));
    block = cache_get(0);
    REQUIRE(block);
    REQUIRE(((superblock_t *)block->data)->free_inodes == expected_sb.free_inodes - files);
    REQUIRE(((superblock_t *)block->data)->free_blocks == 0);
    ((superblock_t *)block->data)->free_blocks = expected_sb.free_blocks;
    cache_mark_dirty(block);
    cache_release(block);
    REQUIRE(fs_flush() == 0);
    REQUIRE(fs_test_counts(files, 0));
    REQUIRE(fs_create("/retry") == 0);
    REQUIRE(fs_flush() == 0);
    REQUIRE(fs_test_created_entry(files + 2, "retry", files + 1));
    REQUIRE(fs_test_counts(files + 1, 1));
    return 1;
}

/* Check the on-disk layout, including every bitmap bit and unused inode byte. */
static int fs_layout_matches(void) {
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, sector_buffer) == DISK_OK);
    REQUIRE(memcmp(sector_buffer, &expected_sb, BLOCK_SIZE) == 0);

    for (unsigned kind = 0; kind < 2; ++kind) {
        uint32_t start = kind ? expected_sb.inode_bitmap_start : expected_sb.block_bitmap_start;
        uint32_t count = kind ? expected_sb.inode_bitmap_blocks : expected_sb.block_bitmap_blocks;
        uint32_t limit = kind ? expected_sb.inode_count : expected_sb.total_blocks;
        for (uint32_t block = 0; block < count; ++block) {
            REQUIRE(disk_read(FS_TEST_DRIVE, start + block, sector_buffer) == DISK_OK);
            for (uint32_t bit = 0; bit < BLOCK_SIZE * 8; ++bit) {
                uint32_t index = block * BLOCK_SIZE * 8 + bit;
                int used = index >= limit || (kind ? index == 0 : index <= expected_sb.data_start);
                REQUIRE(((sector_buffer[bit / 8] >> (bit % 8)) & 1) == used);
            }
        }
    }

    uint8_t expected[BLOCK_SIZE];
    for (uint32_t block = 0; block < expected_sb.inode_blocks; ++block) {
        memset(expected, 0, BLOCK_SIZE);
        if (block == 0) {
            inode_t root = {0};
            root.type = FILE_TYPE_DIRECTORY;
            root.location.direct_pointers[0] = expected_sb.data_start;
            root.size = 2 * sizeof(dir_entry_t);
            memcpy(expected, &root, sizeof(root));
        }
        REQUIRE(disk_read(FS_TEST_DRIVE, expected_sb.inode_start + block, sector_buffer) == DISK_OK);
        REQUIRE(memcmp(sector_buffer, expected, BLOCK_SIZE) == 0);
    }

    memset(expected, 0, BLOCK_SIZE);
    dir_entry_t entries[2] = {0};
    entries[0].filename[0] = '.';
    entries[1].filename[0] = '.';
    entries[1].filename[1] = '.';
    /* Both entries point to inode 0; the remaining directory bytes stay zero. */
    memcpy(expected, entries, sizeof(entries));
    REQUIRE(disk_read(FS_TEST_DRIVE, expected_sb.data_start, sector_buffer) == DISK_OK);
    REQUIRE(memcmp(sector_buffer, expected, BLOCK_SIZE) == 0);
    return 1;
}

/* A failed init must allow retry; an invalid magic number must trigger format. */
static int kernel_fs_init(void) {
    REQUIRE(fs_init(4) == -1); /* IDE exposes only drives 0 through 3. */
    fill_sector(sector_buffer, 0xa5);
    REQUIRE(disk_write(FS_TEST_DRIVE, 0, sector_buffer) == DISK_OK);
    REQUIRE(fs_init(FS_TEST_DRIVE) == 0);
    return fs_layout_matches();
}

/* Repeated initialization must preserve existing contents rather than format again. */
static int kernel_fs_init_repeat(void) {
    uint8_t saved[BLOCK_SIZE];
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, saved) == DISK_OK);
    saved[BLOCK_SIZE - 1] = 0x5a; /* Marker in the superblock's unused padding. */
    REQUIRE(disk_write(FS_TEST_DRIVE, 0, saved) == DISK_OK);
    REQUIRE(fs_init(FS_TEST_DRIVE) == 0);
    REQUIRE(fs_init(FS_TEST_DRIVE) == 0);
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, sector_buffer) == DISK_OK);
    REQUIRE(memcmp(sector_buffer, saved, BLOCK_SIZE) == 0);
    return 1;
}

/* Start with nonzero metadata so missing clears cannot pass by accident.
 * Check format twice, and ensure the next ordinary data sector is untouched.
 */
static int kernel_fs_format(void) {
    REQUIRE(test_drain_cache(0));
    fill_sector(sector_buffer, 0xa5);
    for (uint32_t block = 0; block < fs_backup_blocks; ++block)
        REQUIRE(disk_write(FS_TEST_DRIVE, block, sector_buffer) == DISK_OK);

    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        REQUIRE(fs_format(FS_TEST_DRIVE) == 0);
        REQUIRE(fs_layout_matches());
        REQUIRE(disk_read(FS_TEST_DRIVE, expected_sb.data_start + 1, sector_buffer) == DISK_OK);
        for (unsigned byte = 0; byte < BLOCK_SIZE; ++byte)
            REQUIRE(sector_buffer[byte] == 0xa5);
    }
    return 1;
}

/* Formatting a nonexistent drive must fail without changing the current disk. */
static int kernel_fs_format_invalid(void) {
    uint8_t saved[BLOCK_SIZE];
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, saved) == DISK_OK);
    REQUIRE(fs_format(4) == -1);
    REQUIRE(disk_read(FS_TEST_DRIVE, 0, sector_buffer) == DISK_OK);
    REQUIRE(memcmp(sector_buffer, saved, BLOCK_SIZE) == 0);
    return 1;
}

/* Like test_block_cache, verify through direct disk reads and always restore.
 * fs_init has no reset API: run this suite once, then reboot before mounting.
 */
void test_fs(suite_result_t *result) {
    static const kernel_test_case_t cases[] = {
        {"fs_init failure, retry and automatic format", kernel_fs_init, .required = 1},
        {"fs_init repeated calls preserve contents", kernel_fs_init_repeat},
        {"fs_format layout, root, bitmaps and repeat", kernel_fs_format},
        {"fs_format rejects missing drive", kernel_fs_format_invalid},
        {"fs_create persists empty files and maximum-length names", kernel_fs_create},
        {"fs_create rejects invalid paths without changing metadata", kernel_fs_create_invalid},
        {"fs_create rejects duplicates and parents that are files", kernel_fs_create_duplicate},
        {"fs_create grows into another direct block", kernel_fs_create_direct_growth},
        {"fs_create grows into single indirection", kernel_fs_create_indirect_growth},
        {"fs_create handles inode/block exhaustion and retry", kernel_fs_create_exhaustion},
    };
    *result = (suite_result_t){.name = "Filesystem", .total = TEST_COUNT(cases)};
    disk_info_t info;
    if (disk_get_info(FS_TEST_DRIVE, &info) != DISK_OK || !info.writable ||
        info.sector_size != BLOCK_SIZE || info.sector_count < 2 * CACHE_SIZE) {
        printk("Filesystem tests SKIPPED: writable ATA drive 1 with at least 32 sectors is required.\n");
        return;
    }

    /* Build the expected geometry independently of the superblock on disk. */
    memset(&expected_sb, 0, sizeof(expected_sb));
    expected_sb.magic_number = MAGIC_NUMBER;
    expected_sb.total_blocks = info.sector_count;
    expected_sb.inode_count = info.sector_count / BLOCKS_PER_INODE;
    expected_sb.block_bitmap_start = 1;
    expected_sb.block_bitmap_blocks = DIV_ROUND_UP(info.sector_count, BLOCK_SIZE * 8);
    expected_sb.inode_bitmap_start = 1 + expected_sb.block_bitmap_blocks;
    expected_sb.inode_bitmap_blocks = DIV_ROUND_UP(expected_sb.inode_count, BLOCK_SIZE * 8);
    expected_sb.inode_start = expected_sb.inode_bitmap_start + expected_sb.inode_bitmap_blocks;
    expected_sb.inode_blocks = DIV_ROUND_UP(expected_sb.inode_count, INODES_PER_BLOCK);
    expected_sb.data_start = expected_sb.inode_start + expected_sb.inode_blocks;
    if (expected_sb.inode_count == 0 || expected_sb.data_start + FS_CREATE_BACKUP_DATA_BLOCKS > info.sector_count ||
        expected_sb.data_start + FS_CREATE_BACKUP_DATA_BLOCKS > FS_BACKUP_MAX_BLOCKS) {
        printk("Filesystem tests SKIPPED: disk layout exceeds the test backup limits.\n");
        return;
    }
    expected_sb.data_blocks = info.sector_count - expected_sb.data_start;
    expected_sb.free_blocks = expected_sb.data_blocks - 1;
    expected_sb.free_inodes = expected_sb.inode_count - 1;
    expected_sb.root_inode = 0;
    fs_backup_blocks = expected_sb.data_start + FS_CREATE_BACKUP_DATA_BLOCKS;

    uint8_t *backup = mem_kalloc(fs_backup_blocks * BLOCK_SIZE);
    if (!backup) {
        printk("Filesystem tests SKIPPED: could not allocate backup.\n");
        return;
    }
    if (!test_drain_cache(0)) {
        result->aborted = 1;
        printk("Filesystem tests ABORTED: cache cleanup failed.\n");
        mem_kfree(backup);
        return;
    }
    if (!test_backup_sectors(FS_TEST_DRIVE, 0, fs_backup_blocks, backup)) {
        result->aborted = 1;
        printk("Filesystem tests ABORTED: backup read failed.\n");
        mem_kfree(backup);
        return;
    }

    unsigned failed = run_kernel_cases(result, cases, NULL);

    /* Clear cached test data before restoring the original disk contents. */
    unsigned restore_failed = !test_drain_cache(0);
    restore_failed += test_restore_sectors(FS_TEST_DRIVE, 0, fs_backup_blocks, backup);
    if (disk_flush(FS_TEST_DRIVE) != DISK_OK) ++restore_failed;
    mem_kfree(backup);
    result->restore_errors = restore_failed;
    printk("Filesystem tests: %d failed; restore errors: %d\n", failed, restore_failed);
}
