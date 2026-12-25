#include "include/fs.h"

#if !__STDC_HOSTED__
#include "include/scheduler.h"
#include "include/thread.h"
#define FS_FD_TABLES (MAX_TASKS + 1)
#else
#define FS_FD_TABLES 1
#endif

#define FD_OPEN 1

/* One cache-backed filesystem is active at a time. */
static uint8_t initialized;
static fd_table_t fd_tables[FS_FD_TABLES];
/* An unlinked inode whose blocks still need to be reclaimed after an I/O error. */
static int pending_unlink = -1;

static unsigned fs_current_table(void) {
#if !__STDC_HOSTED__
    if (scheduler.current) return 1 + (unsigned)(scheduler.current - tcb_array);
#endif
    return 0;
}

#if !__STDC_HOSTED__
static void fs_restore_interrupts(uint32_t *flags) {
    __asm__ volatile ("pushl %0; popfl" : : "r"(*flags) : "memory", "cc");
}
#define FS_GUARD \
    uint32_t irq_flags __attribute__((cleanup(fs_restore_interrupts))); \
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(irq_flags) : : "memory")
#else
#define FS_GUARD ((void)0)
#endif

/* Pin only blocks whose contents must survive another cache acquisition. */
static int fs_pin(cache_block_t *block) {
    int was_locked = block->flag_bits & LOCKED_FLAG;
    block->flag_bits |= LOCKED_FLAG;
    return was_locked;
}

static void fs_unpin(cache_block_t *block, int was_locked) {
    if (!was_locked) block->flag_bits &= ~LOCKED_FLAG;
    cache_release(block);
}

/* Set or clear one allocation bit relative to the supplied bitmap start.
 * A set bit means reserved/allocated; return -1 on invalid input or cache failure.
 * Dirty data is written later by the cache's flush or eviction path. */
int bitmap_set(uint32_t block_num, uint32_t block_bitmap_start, int set)
{
    if (set < 0 || set > 1) {
        return -1;
    }
    uint32_t bits_per_block = BLOCK_SIZE * 8;

    uint32_t bitmap_block =
        block_num / bits_per_block;

    uint32_t bit =
        block_num % bits_per_block;

    cache_block_t *block =
        cache_get(block_bitmap_start + bitmap_block);

    if (!block) {
        return -1;
    }

    uint8_t *bitmap = (uint8_t *)block->data;

    if (set) {
        bitmap[bit / 8] |= (1 << (bit % 8));
    } else {
        bitmap[bit / 8] &= ~(1 << (bit % 8));
    }

    cache_mark_dirty(block);
    cache_release(block);

    return 0;
}
int bitmap_read(uint32_t block_num, uint32_t block_bitmap_start)
{
    uint32_t bits_per_block = BLOCK_SIZE * 8;

    uint32_t bitmap_block =
        block_num / bits_per_block;

    uint32_t bit =
        block_num % bits_per_block;

    cache_block_t *block =
        cache_get(block_bitmap_start + bitmap_block);

    if (!block) {
        return -1;
    }

    uint8_t *bitmap = (uint8_t *)block->data;

    int value = (bitmap[bit / 8] & (1 << (bit % 8))) != 0;

    cache_release(block);

    return value;
}
typedef struct {
    uint32_t block;
    unsigned slot;
    uint16_t inode;
} dir_match_t;

/* Search in directory order, distinguishing absence from an I/O error. */
static int fs_find_dir_entry(uint32_t number, unsigned depth, const char *name,
                             dir_match_t *match) {
    if (!number) return 1;
    cache_block_t *block = cache_get(number);
    if (!block) return -1;
    if (depth == 0) {
        dir_entry_t *entries = (dir_entry_t *)block->data;
        for (unsigned i = 0; i < ENTRIES_PER_DIR_BLOCK; i++) {
            if (strcmp(entries[i].filename, name) == 0) {
                *match = (dir_match_t){number, i, entries[i].inode_index};
                cache_release(block);
                return 0;
            }
        }
        cache_release(block);
        return 1;
    }
    uint32_t pointers[POINTERS_PER_BLOCK];
    memcpy(pointers, block->data, BLOCK_SIZE);
    cache_release(block);
    for (unsigned i = 0; i < POINTERS_PER_BLOCK; i++) {
        int result = fs_find_dir_entry(pointers[i], depth - 1, name, match);
        if (result != 1) return result;
    }
    return 1;
}

static uint32_t *fs_pointer_roots(location_t *location, unsigned depth) {
    if (depth == 0) return location->direct_pointers;
    if (depth == 1) return location->indirect_pointer;
    return location->double_indirect_pointer;
}

static unsigned fs_root_count(unsigned depth) {
    if (depth == 0) return N_DIRECT_POINTERS;
    if (depth == 1) return N_INDIRECT_POINTERS;
    return N_DOUBLE_INDIRECT_POINTERS;
}

static int fs_find_in_dir(inode_t *dir, const char *name, dir_match_t *match) {
    if (!dir || dir->type != FILE_TYPE_DIRECTORY || !name || !name[0]) return -1;
    location_t location = dir->location;
    for (unsigned depth = 0; depth <= 2; depth++) {
        uint32_t *roots = fs_pointer_roots(&location, depth);
        for (unsigned i = 0; i < fs_root_count(depth); i++) {
            int result = fs_find_dir_entry(roots[i], depth, name, match);
            if (result != 1) return result;
        }
    }
    return 1;
}

int fs_lookup_dir_entry_inode_index(inode_t *dir, const char *name) {
    dir_match_t match;
    return fs_find_in_dir(dir, name, &match) == 0 ? match.inode : -1;
}
/* Resolve the containing directory of an absolute path, e.g. /a/b -> /a.
 * All components must be nonempty and fit MAX_FILENAME_LEN; the final name is
 * validated but need not exist. Root-only and trailing-slash paths are rejected.
 * On success, return 0 and transfer the current block acquisition to the caller:
 * use parent_handle->inode, then cache_release(parent_handle->block).
 * On failure, return -1, release acquired blocks, and leave the output untouched.
 * WARNING: The caller is responsible for managing the lifecycle of the returned block and inode.
 */
static int fs_lookup_parent_len(const char *path, size_t path_len,
                                inode_handle_t *parent_handle) {
    if (!path || !parent_handle || path_len < 2 ||
        path[0] != '/' || path[path_len - 1] == '/') {
        return -1;
    }
    cache_block_t *sb_block = cache_get(0);
    if (!sb_block) {
        return -1;
    }
    superblock_t *sb = (superblock_t *)sb_block->data;
    /* Keep scalar metadata locally before releasing the superblock. */
    uint32_t inode_start = sb->inode_start;
    uint32_t root_inode = sb->root_inode;
    uint32_t inode_count = sb->inode_count;
    cache_release(sb_block);
    size_t path_idx = 1;
    /* Divide to choose the inode-table block; take the remainder for its slot. */
    if (root_inode >= inode_count) return -1;
    cache_block_t *current_inode_block = cache_get(inode_start+root_inode / INODES_PER_BLOCK);
    if (!current_inode_block) {
        return -1;
    }
    inode_t *inodes = (inode_t *)(current_inode_block->data);
    inode_t* current_inode = &inodes[root_inode % INODES_PER_BLOCK];
    char name[MAX_FILENAME_LEN+1];
    while (path_idx < path_len) {
        if (current_inode->type != FILE_TYPE_DIRECTORY) {
            cache_release(current_inode_block);
            return -1;
        }
        uint32_t name_idx = 0;
        /* Leave room for the terminator, including when validating the leaf. */
        while (path_idx < path_len && path[path_idx] != '/') {
            if (name_idx >= MAX_FILENAME_LEN) {     
                cache_release(current_inode_block);
                return -1; // filename too long
            }
            name[name_idx++] = path[path_idx++];
        }
        name[name_idx] = '\0'; // null-terminate the filename
        if (name_idx == 0) {
            cache_release(current_inode_block);
            return -1;
        }
        /* At the leaf, current_inode is already the containing directory. */
        if (path_idx == path_len) {
            /* Keep this acquisition for the caller rather than releasing it. */
            parent_handle->block = current_inode_block;
            parent_handle->inode = current_inode;
            return 0;
        }
        path_idx++; // skip the slash
        
        inode_t dir = *current_inode;
        cache_release(current_inode_block);
        int inode_index = fs_lookup_dir_entry_inode_index(&dir, name);
        /* Reject missing entries and indices outside the inode table. */
        if (inode_index < 0 || (uint32_t)inode_index >= inode_count) {
            return -1;
        }
        current_inode_block = cache_get(inode_start + inode_index / INODES_PER_BLOCK);
        if (!current_inode_block) {
            return -1;
        }
        inodes = (inode_t *)(current_inode_block->data);
        current_inode = &inodes[inode_index % INODES_PER_BLOCK];
    }
    cache_release(current_inode_block);
    return -1;
}

int fs_lookup_parent(const char *path, inode_handle_t *parent_handle) {
    return path ? fs_lookup_parent_len(path, strlen(path), parent_handle) : -1;
}


/* Allocate an inode representable in a directory entry. */
int fs_alloc_inode(void) {
    cache_block_t *block = cache_get(0);
    if (!block) return -1;
    int locked = fs_pin(block);
    superblock_t *sb = (superblock_t *)block->data;
    uint32_t count = sb->inode_count;
    if (count > UINT16_MAX + 1u) count = UINT16_MAX + 1u;
    int result = -1;
    for (uint32_t i = 0; sb->free_inodes && i < count; i++) {
        int used = bitmap_read(i, sb->inode_bitmap_start);
        if (used < 0) break;
        if (used) continue;
        if (bitmap_set(i, sb->inode_bitmap_start, 1) == 0) {
            sb->free_inodes--;
            cache_mark_dirty(block);
            result = i;
        }
        break;
    }
    fs_unpin(block, locked);
    return result;
}

static int fs_dealloc_inode(uint32_t number) {
    cache_block_t *block = cache_get(0);
    if (!block) return -1;
    int locked = fs_pin(block);
    superblock_t *sb = (superblock_t *)block->data;
    int result = bitmap_set(number, sb->inode_bitmap_start, 0);
    if (result == 0) {
        sb->free_inodes++;
        cache_mark_dirty(block);
    }
    fs_unpin(block, locked);
    return result;
}

/**
 * Get a handle to an inode.
 * @param inode_index The index of the inode to get.
 * @param handle A pointer to the handle to fill in.
 * @return 0 on success, -1 on failure.
 * WARNING: The caller is responsible for managing the lifecycle of the returned block and inode.
 */
int fs_get_inode(int inode_index, inode_handle_t *handle) {
    cache_block_t *sb_block = cache_get(0);
    if (!sb_block) {
        return -1;
    }
    superblock_t *sb = (superblock_t *)sb_block->data;
    uint32_t inode_start = sb->inode_start;
    uint32_t inode_count = sb->inode_count;
    cache_release(sb_block);
    if (inode_index < 0 || (uint32_t)inode_index >= inode_count) {
        return -1; // invalid inode index
    }
    cache_block_t *inode_block = cache_get(inode_start + inode_index / INODES_PER_BLOCK);
    if (!inode_block) {
        return -1;
    }
    inode_t *inodes = (inode_t *)(inode_block->data);
    if (!handle) {
        cache_release(inode_block);
        return -1; // memory allocation failure
    }
    handle->block = inode_block;
    handle->inode = &inodes[inode_index % INODES_PER_BLOCK];
    return 0;
}
/* Reserve and zero a data or pointer block before publishing its number. */
static uint32_t fs_alloc_block(void) {
    cache_block_t *sb_block = cache_get(0);
    if (!sb_block) return 0;
    int sb_locked = fs_pin(sb_block);
    superblock_t *sb = (superblock_t *)sb_block->data;
    uint32_t result = 0;
    const uint32_t bits = BLOCKS_PER_BITMAP_BLOCK;

    for (uint32_t base = sb->data_start / bits;
         sb->free_blocks && base < sb->block_bitmap_blocks; base++) {
        cache_block_t *block = cache_get(sb->block_bitmap_start + base);
        if (!block) break;
        uint32_t first = base == sb->data_start / bits ? sb->data_start % bits : 0;
        for (uint32_t bit = first; bit < bits && base * bits + bit < sb->total_blocks; bit++) {
            if (block->data[bit / 8] == 0xff) {
                bit |= 7;
                continue;
            }
            uint8_t mask = 1u << (bit % 8);
            if (block->data[bit / 8] & mask) continue;
            uint32_t number = base * bits + bit;
            int locked = fs_pin(block);
            cache_block_t *fresh = cache_get(number);
            if (fresh) {
                memset(fresh->data, 0, BLOCK_SIZE);
                cache_mark_dirty(fresh);
                cache_release(fresh);
                block->data[bit / 8] |= mask;
                cache_mark_dirty(block);
                sb->free_blocks--;
                cache_mark_dirty(sb_block);
                result = number;
            }
            fs_unpin(block, locked);
            goto done;
        }
        cache_release(block);
    }
done:
    fs_unpin(sb_block, sb_locked);
    return result;
}

static int fs_dealloc_block(uint32_t number) {
    cache_block_t *block = cache_get(0);
    if (!block) return -1;
    int locked = fs_pin(block);
    superblock_t *sb = (superblock_t *)block->data;
    int result = -1;
    if (number > sb->data_start && number < sb->total_blocks &&
        bitmap_read(number, sb->block_bitmap_start) == 1 &&
        bitmap_set(number, sb->block_bitmap_start, 0) == 0) {
        sb->free_blocks++;
        cache_mark_dirty(block);
        result = 0;
    }
    fs_unpin(block, locked);
    return result;
}

/* Translate a logical block to a pointer slot and allocate a missing branch
 * for growth. A failed allocation leaves the existing pointer tree intact. */
static int fs_map_branch(uint32_t *number, unsigned depth, uint32_t index,
                         int allocate, uint32_t *result) {
    uint32_t current = *number;
    if (!current && allocate) {
        current = fs_alloc_block();
        if (!current) return -1;
    }
    if (!depth || !current) {
        if (allocate) *number = current;
        *result = current;
        return 0;
    }

    cache_block_t *block = cache_get(current);
    if (!block) goto rollback;
    uint32_t span = depth == 2 ? POINTERS_PER_BLOCK : 1;
    uint32_t *child = &((uint32_t *)block->data)[index / span];
    uint32_t previous = *child;
    int locked = fs_pin(block);
    int status = fs_map_branch(child, depth - 1, index % span, allocate, result);
    if (*child != previous) cache_mark_dirty(block);
    fs_unpin(block, locked);
    if (status == 0) {
        *number = current;
        return 0;
    }

rollback:
    if (current != *number) fs_dealloc_block(current);
    return -1;
}

static int fs_map_block(inode_t *inode, uint32_t index, int allocate,
                        uint32_t *result) {
    uint32_t span = 1;
    for (unsigned depth = 0; depth <= 2; depth++, span *= POINTERS_PER_BLOCK) {
        unsigned roots = fs_root_count(depth);
        if (index < roots * span) {
            uint32_t *root = &fs_pointer_roots(&inode->location, depth)[index / span];
            return fs_map_branch(root, depth, index % span, allocate, result);
        }
        index -= roots * span;
    }
    return -1;
}

//Filesystem lifecycle


 /* Mount once, formatting the selected drive if its superblock magic is absent.
 * @param drive_num The number of the drive to initialize. should be 1 by default.
 * @return 0 on success, -1 on failure.
 */
    int fs_init(int drive_num) {
        FS_GUARD;
        if (initialized) {
            return 0; // already initialized
        }
        if (drive_num > 3) {
            return -1; // invalid drive number
        }
        if (drive_num < 1) {
            return -1; // invalid drive number
        }

        cache_init(drive_num);
        cache_block_t *superblock = cache_get(0); // load the superblock into the cache
        if (!superblock) {
            return -1;
        }
        superblock_t *sb = (superblock_t *)superblock->data;
        if (sb->magic_number != MAGIC_NUMBER) { // if superblock is not valid, format the filesystem
            cache_release(superblock);
            int err = fs_format(drive_num);
            if (err != DISK_OK) {
                return err;
            }
            superblock = cache_get(0); // reload the superblock after formatting
            if (!superblock) {
                return -1;
            }
            sb = (superblock_t *)superblock->data;
        }
        cache_release(superblock); // this should keep the superblock in cache.
        initialized = 1;    
        return 0;
    }

/* Build an empty filesystem on the cache's currently selected drive.
 * Layout: superblock | block bitmap | inode bitmap | inode table | data.
 * The root directory consumes inode 0 and the first data block. This overwrites
 * filesystem metadata; errors can leave a partially formatted filesystem.
 * The caller must initialize the cache for drive_num before calling here. */
int fs_format(int drive_num) {
    FS_GUARD;

    if (drive_num < 1 || drive_num > 3) {
        return -1; // invalid drive number
    }
    disk_info_t info;
    if (disk_get_info(drive_num, &info) != DISK_OK) {
        return -1;
    }
    uint64_t total_bytes = ((uint64_t)info.sector_count * info.sector_size); // sector size should be 512 bytes, so the next line shouldn't matter, but just to be safe
    uint64_t total_blocks = total_bytes / BLOCK_SIZE;
    uint32_t inode_count = total_blocks / BLOCKS_PER_INODE;
    uint32_t block_bitmap_blocks = DIV_ROUND_UP(total_blocks, BLOCK_SIZE * 8);
    uint32_t inode_bitmap_blocks = DIV_ROUND_UP(inode_count, BLOCK_SIZE * 8);
    uint32_t inode_table_blocks = DIV_ROUND_UP(inode_count, INODES_PER_BLOCK);
    if (total_blocks == 0 || inode_count == 0) {
        return -1;
    }
    if (total_blocks > UINT32_MAX) {
        return -1;
    }


    /* Round each metadata region up to whole blocks; zero initialization also
     * clears reserved superblock bytes before writing the on-disk structure. */
    superblock_t sb = {0};
    sb.magic_number = MAGIC_NUMBER;
    sb.total_blocks = total_blocks;
    sb.inode_start = block_bitmap_blocks + inode_bitmap_blocks + 1;
    sb.inode_blocks = inode_table_blocks;
    sb.inode_count = inode_count;
    sb.free_inodes = inode_count-1;
    sb.block_bitmap_start = 1;
    sb.inode_bitmap_start = 1 + block_bitmap_blocks;
    sb.block_bitmap_blocks = block_bitmap_blocks;
    sb.inode_bitmap_blocks = inode_bitmap_blocks;
    sb.data_start = sb.inode_start + sb.inode_blocks;
    if (sb.data_start >= total_blocks) {
        return -1;
    }
    sb.data_blocks = (uint32_t)total_blocks - sb.data_start;
    sb.free_blocks = sb.data_blocks-1;
    sb.root_inode = 0; // root inode is the first inode in the inode table
    
    
    memset(fd_tables, 0, sizeof(fd_tables));
    pending_unlink = -1;

    /* Begin with every bitmap bit clear, then reserve metadata and root data. */
    for (uint32_t i = 0; i < block_bitmap_blocks + inode_bitmap_blocks; i++) {
        cache_block_t *block = cache_get(sb.block_bitmap_start + i);
        if (block) {
            memset(block->data, 0, BLOCK_SIZE);
            cache_mark_dirty(block);
            cache_release(block);
        }
        else {
            // Failed to get the block from cache, this could indicate an error
            return -1;
        }
    }
    /* The inclusive endpoint reserves data_start for the root directory. */
    for (uint32_t i = 0; i <= sb.data_start; i++) {
        if (bitmap_set(i, sb.block_bitmap_start, 1) != 0) {
            return -1;
        }
    }
    /* Mark bitmap padding as occupied so allocation cannot select nonexistent
     * blocks beyond the device's actual capacity. */
    uint32_t padding_blocks = block_bitmap_blocks * BLOCK_SIZE*8 - total_blocks;
    for (uint32_t i = total_blocks; i < total_blocks + padding_blocks; i++) {
        if (bitmap_set(i, sb.block_bitmap_start, 1) != 0) {
            return -1;
        }
    }
    // do the same for the inode bitmap, marking all non-existent inodes as used
    uint32_t padding_inodes = inode_bitmap_blocks * BLOCK_SIZE*8 - inode_count;
    for (uint32_t i = inode_count; i < inode_count + padding_inodes; i++) {
        if (bitmap_set(i, sb.inode_bitmap_start, 1) != 0) {
            return -1;
        }
    }
    // now setup the root inode
    if (bitmap_set(0, sb.inode_bitmap_start, 1) != 0) {
        return -1;
    }
    // now setup the root inode structure

    // clear out inodes first
    for (uint32_t i = 0; i < sb.inode_blocks; i++) {
        cache_block_t *inode_block = cache_get(sb.inode_start + i);
        if (inode_block) {
            memset(inode_block->data, 0, BLOCK_SIZE);
            cache_mark_dirty(inode_block);
            cache_release(inode_block);
        } else {
            return -1;
        }
    }
    cache_block_t *root_inode_block = cache_get(sb.inode_start);
    if (!root_inode_block) {
        return -1;
    }
    // setup the root inode structure
    inode_t *root_inode = (inode_t *)root_inode_block->data;
    root_inode->type = FILE_TYPE_DIRECTORY;
    root_inode->location.direct_pointers[0] = sb.data_start;
    root_inode->size = 2 * sizeof(dir_entry_t); // for "." and ".." entries
    cache_mark_dirty(root_inode_block);
    cache_release(root_inode_block);
    /* Both root's self entry and parent entry refer back to root inode 0. */
    cache_block_t *root_dir_block = cache_get(sb.data_start);
    if (!root_dir_block) {
        return -1;
    }
    dir_entry_t *root_dir = (dir_entry_t *)root_dir_block->data;
    memset(root_dir, 0, BLOCK_SIZE);
    // add "." entry
    root_dir[0].filename[0] = '.';
    root_dir[0].filename[1] = '\0';
    root_dir[0].inode_index = 0; // root inode itself
    // add ".." entry
    root_dir[1].filename[0] = '.';
    root_dir[1].filename[1] = '.';
    root_dir[1].filename[2] = '\0';
    root_dir[1].inode_index = 0; // root inode itself
    cache_mark_dirty(root_dir_block);
    cache_release(root_dir_block);
    cache_flush_all();
    /* Flush the layout before publishing the superblock and its magic number.
     * This is ordered initialization, not an atomic format transaction. */
    cache_block_t *superblock = cache_get(0);
    if (!superblock) {
        return -1;
    }
    memset(superblock->data, 0, BLOCK_SIZE);
    memcpy(superblock->data, &sb, sizeof(superblock_t));
    cache_mark_dirty(superblock);
    cache_release(superblock);
    cache_flush_all(); // want to flush superblock last
    return 0;
}

/* Parse a leaf and resolve its parent. A single trailing slash is accepted
 * for directories and excluded from the component passed to the resolver. */
static int fs_parent_and_name(const char *path, int allow_slash,
                              inode_handle_t *parent, char *name) {
    if (!path || path[0] != '/') return -1;
    size_t end = strlen(path);
    if (end > 1 && allow_slash && path[end - 1] == '/') end--;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/') start--;
    size_t length = end - start;
    if (length == 0 || length > MAX_FILENAME_LEN) return -1;
    memcpy(name, (char *)path + start, length);
    name[length] = '\0';
    return fs_lookup_parent_len(path, end, parent);
}

static int fs_special_name(const char *name) {
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

static int fs_create_node(const char *path, file_type_t type) {
    inode_handle_t parent;
    char name[MAX_FILENAME_LEN + 1];
    if (fs_parent_and_name(path, type == FILE_TYPE_DIRECTORY, &parent, name) < 0)
        return -1;

    int parent_locked = fs_pin(parent.block);
    int result = -1;
    dir_match_t match;
    if (fs_special_name(name) || fs_find_in_dir(parent.inode, name, &match) != 1)
        goto done;

    uint16_t parent_index = 0;
    if (type == FILE_TYPE_DIRECTORY) {
        if (fs_find_in_dir(parent.inode, ".", &match) != 0) goto done;
        parent_index = match.inode;
    }
    int index = fs_alloc_inode();
    if (index < 0) goto done;

    uint32_t directory = 0;
    inode_handle_t child;
    if (fs_get_inode(index, &child) < 0) goto free_inode;
    int child_locked = fs_pin(child.block);
    inode_t inode = { .type = type };
    if (type == FILE_TYPE_DIRECTORY) {
        directory = fs_alloc_block();
        if (!directory) goto free_child;
        cache_block_t *block = cache_get(directory);
        if (!block) goto free_child;
        dir_entry_t *entries = (dir_entry_t *)block->data;
        entries[0] = (dir_entry_t){ ".", index };
        entries[1] = (dir_entry_t){ "..", parent_index };
        cache_mark_dirty(block);
        cache_release(block);
        inode.location.direct_pointers[0] = directory;
        inode.size = 2 * sizeof(dir_entry_t);
    }

    uint32_t slot = parent.inode->size / sizeof(dir_entry_t);
    uint32_t number;
    if (fs_map_block(parent.inode, slot / ENTRIES_PER_DIR_BLOCK, 1, &number) < 0)
        goto free_child;
    /* Publish any new mapping while the inode is held, even if data I/O fails. */
    cache_mark_dirty(parent.block);
    cache_block_t *block = cache_get(number);
    if (!block) goto free_child;

    dir_entry_t entry = { .inode_index = index };
    memcpy(entry.filename, name, strlen(name) + 1);
    ((dir_entry_t *)block->data)[slot % ENTRIES_PER_DIR_BLOCK] = entry;
    cache_mark_dirty(block);
    cache_release(block);
    *child.inode = inode;
    cache_mark_dirty(child.block);
    parent.inode->size += sizeof(dir_entry_t);
    fs_unpin(child.block, child_locked);
    result = 0;
    goto done;

free_child:
    if (directory) fs_dealloc_block(directory);
    fs_unpin(child.block, child_locked);
free_inode:
    fs_dealloc_inode(index);
done:
    fs_unpin(parent.block, parent_locked);
    return result;
}
int fs_lookup_inode(const char *path, inode_handle_t *handle)
{
    if (!path || !handle || path[0] != '/')
        return -1;

    uint32_t index;

    // Special case for root
    if (path[1] == '\0') {
        cache_block_t *block = cache_get(0);
        if (!block) return -1;

        index = ((superblock_t *)block->data)->root_inode;
        cache_release(block);
    } else {
        inode_handle_t parent;
        char name[MAX_FILENAME_LEN + 1];

        if (fs_parent_and_name(path, 1, &parent, name) < 0)
            return -1;

        inode_t dir = *parent.inode;
        cache_release(parent.block);

        int result = fs_lookup_dir_entry_inode_index(&dir, name);
        if (result < 0)
            return -1;

        index = result;
    }

    return fs_get_inode(index, handle);
}
int fs_create(const char *path) {
    FS_GUARD;
    return fs_create_node(path, FILE_TYPE_FILE);
}

int fs_mkdir(const char *path) {
    FS_GUARD;
    return fs_create_node(path, FILE_TYPE_DIRECTORY);
}

static fd_table_entry_t *fs_fd_entry(int fd) {
    if (fd < 0 || fd >= MAX_FD_ENTRIES) return NULL;
    fd_table_entry_t *entry = &fd_tables[fs_current_table()].entries[fd];
    return entry->status_flags & FD_OPEN ? entry : NULL;
}

int fs_open(const char *path) {
    FS_GUARD;
    if (!path || path[0] != '/') return -1;

    fd_table_t *table = &fd_tables[fs_current_table()];
    int fd = 0;
    while (fd < MAX_FD_ENTRIES && (table->entries[fd].status_flags & FD_OPEN)) fd++;
    if (fd == MAX_FD_ENTRIES) return -1;

    uint32_t index;
    if (path[1] == '\0') {
        cache_block_t *block = cache_get(0);
        if (!block) return -1;
        index = ((superblock_t *)block->data)->root_inode;
        cache_release(block);
    } else {
        inode_handle_t parent;
        char name[MAX_FILENAME_LEN + 1];
        if (fs_parent_and_name(path, 1, &parent, name) < 0) return -1;
        inode_t dir = *parent.inode;
        cache_release(parent.block);
        dir_match_t match;
        if (fs_find_in_dir(&dir, name, &match) != 0) return -1;
        index = match.inode;
    }
    inode_handle_t handle;
    if (fs_get_inode(index, &handle) < 0) return -1;
    file_type_t type = handle.inode->type;
    cache_release(handle.block);
    if (type != FILE_TYPE_FILE && type != FILE_TYPE_DIRECTORY) return -1;
    if (type == FILE_TYPE_FILE && path[strlen(path) - 1] == '/') return -1;

    table->entries[fd] = (fd_table_entry_t){ .status_flags = FD_OPEN, .inode_num = index };
    return fd;
}

int fs_close(int fd) {
    FS_GUARD;
    fd_table_entry_t *entry = fs_fd_entry(fd);
    if (!entry) return -1;
    *entry = (fd_table_entry_t){0};
    return 0;
}

int fs_lseek(int fd, uint32_t offset) {
    FS_GUARD;
    fd_table_entry_t *entry = fs_fd_entry(fd);
    inode_handle_t handle;
    if (!entry || fs_get_inode(entry->inode_num, &handle) < 0) return -1;
    entry->file_offset = offset < handle.inode->size ? offset : handle.inode->size;
    cache_release(handle.block);
    return 0;
}

static int fs_read_data(fd_table_entry_t *entry, inode_t *inode, char *buf,
                        uint32_t count) {
    uint32_t offset = entry->file_offset;
    if (offset >= inode->size || count == 0) return 0;
    if (count > inode->size - offset) count = inode->size - offset;

    uint32_t copied = 0;
    while (copied < count) {
        uint32_t in_block = offset % BLOCK_SIZE;
        uint32_t chunk = BLOCK_SIZE - in_block;
        if (chunk > count - copied) chunk = count - copied;
        uint32_t number;
        if (fs_map_block(inode, offset / BLOCK_SIZE, 0, &number) < 0 || !number)
            break;
        cache_block_t *block = cache_get(number);
        if (!block) break;
        memcpy(buf + copied, block->data + in_block, chunk);
        cache_release(block);
        copied += chunk;
        offset += chunk;
    }
    entry->file_offset = offset;
    return copied ? (int)copied : -1;
}

int fs_read(int fd, char *buf, uint32_t n_bytes) {
    FS_GUARD;
    fd_table_entry_t *entry = fs_fd_entry(fd);
    inode_handle_t handle;
    if (!entry || !buf || fs_get_inode(entry->inode_num, &handle) < 0) return -1;
    inode_t inode = *handle.inode;
    cache_release(handle.block);
    return fs_read_data(entry, &inode, buf, n_bytes);
}

int fs_write(int fd, const char *buf, uint32_t n_bytes) {
    FS_GUARD;
    fd_table_entry_t *entry = fs_fd_entry(fd);
    inode_handle_t handle;
    if (!entry || !buf || fs_get_inode(entry->inode_num, &handle) < 0) return -1;
    inode_t *inode = handle.inode;
    uint32_t offset = entry->file_offset;
    if (inode->type != FILE_TYPE_FILE || offset > MAX_FILE_SIZE ||
        n_bytes > MAX_FILE_SIZE - offset) {
        cache_release(handle.block);
        return -1;
    }

    int locked = fs_pin(handle.block);
    uint32_t written = 0;
    while (written < n_bytes) {
        uint32_t in_block = offset % BLOCK_SIZE;
        uint32_t chunk = BLOCK_SIZE - in_block;
        if (chunk > n_bytes - written) chunk = n_bytes - written;
        uint32_t number;
        if (fs_map_block(inode, offset / BLOCK_SIZE, 1, &number) < 0) break;
        cache_mark_dirty(handle.block);
        cache_block_t *block = cache_get(number);
        if (!block) break;
        memcpy(block->data + in_block, (char *)buf + written, chunk);
        cache_mark_dirty(block);
        cache_release(block);
        written += chunk;
        offset += chunk;
        if (offset > inode->size) inode->size = offset;
    }
    entry->file_offset = offset;
    fs_unpin(handle.block, locked);
    return written || !n_bytes ? (int)written : -1;
}

int fs_readdir(int fd, char *buf) {
    FS_GUARD;
    fd_table_entry_t *entry = fs_fd_entry(fd);
    inode_handle_t handle;
    if (!entry || !buf || entry->file_offset % sizeof(dir_entry_t) ||
        fs_get_inode(entry->inode_num, &handle) < 0) return -1;
    inode_t inode = *handle.inode;
    cache_release(handle.block);
    if (inode.type != FILE_TYPE_DIRECTORY ||
        fs_read_data(entry, &inode, buf, sizeof(dir_entry_t)) != sizeof(dir_entry_t))
        return -1;
    return entry->file_offset < inode.size;
}

/* Clear each reference only once its block is returned to the bitmap.
 * Updating the tree in place lets a later call resume after an I/O error. */
static int fs_free_branch(uint32_t *number, unsigned depth) {
    if (!*number) return 0;
    if (depth) {
        cache_block_t *block = cache_get(*number);
        if (!block) return -1;
        int locked = fs_pin(block);
        uint32_t *children = (uint32_t *)block->data;
        for (unsigned i = 0; i < POINTERS_PER_BLOCK; i++) {
            if (!children[i]) continue;
            if (fs_free_branch(&children[i], depth - 1) < 0) {
                fs_unpin(block, locked);
                return -1;
            }
            cache_mark_dirty(block);
        }
        fs_unpin(block, locked);
    }
    if (fs_dealloc_block(*number) < 0) return -1;
    *number = 0;
    return 0;
}

static int fs_reclaim_unlinked(void) {
    if (pending_unlink < 0) return 0;
    inode_handle_t handle;
    if (fs_get_inode(pending_unlink, &handle) < 0) return -1;
    int locked = fs_pin(handle.block);
    int result = -1;
    for (unsigned depth = 0; depth <= 2; depth++) {
        uint32_t *roots = fs_pointer_roots(&handle.inode->location, depth);
        for (unsigned i = 0; i < fs_root_count(depth); i++) {
            if (!roots[i]) continue;
            if (fs_free_branch(&roots[i], depth) < 0) goto done;
            cache_mark_dirty(handle.block);
        }
    }
    if (fs_dealloc_inode(pending_unlink) < 0) goto done;
    memset(handle.inode, 0, sizeof(inode_t));
    cache_mark_dirty(handle.block);
    pending_unlink = -1;
    result = 0;
done:
    fs_unpin(handle.block, locked);
    return result;
}

static int fs_inode_is_open(uint32_t index) {
    for (unsigned table = 0; table < FS_FD_TABLES; table++) {
#if !__STDC_HOSTED__
        if (table && (table > tcb_count || tcb_array[table - 1].state == ZOMBIE ||
                      tcb_array[table - 1].state == UNUSED)) continue;
#endif
        for (int fd = 0; fd < MAX_FD_ENTRIES; fd++) {
            fd_table_entry_t *entry = &fd_tables[table].entries[fd];
            if ((entry->status_flags & FD_OPEN) && entry->inode_num == index) return 1;
        }
    }
    return 0;
}

int fs_unlink(const char *path) {
    FS_GUARD;
    if (fs_reclaim_unlinked() < 0) return -1;
    inode_handle_t parent;
    char name[MAX_FILENAME_LEN + 1];
    if (fs_parent_and_name(path, 1, &parent, name) < 0) return -1;

    int parent_locked = fs_pin(parent.block);
    int result = -1;
    dir_match_t match;
    if (fs_special_name(name) || fs_find_in_dir(parent.inode, name, &match) != 0 ||
        fs_inode_is_open(match.inode) || parent.inode->size < 3 * sizeof(dir_entry_t))
        goto done;

    inode_handle_t child;
    if (fs_get_inode(match.inode, &child) < 0) goto done;
    int child_locked = fs_pin(child.block);
    if (child.inode == parent.inode) goto release_child;
    if (child.inode->type == FILE_TYPE_DIRECTORY) {
        if (child.inode->size != 2 * sizeof(dir_entry_t)) goto release_child;
    } else if (child.inode->type != FILE_TYPE_FILE || path[strlen(path) - 1] == '/') {
        goto release_child;
    }

    uint32_t last_slot = parent.inode->size / sizeof(dir_entry_t) - 1;
    uint32_t last_number;
    if (fs_map_block(parent.inode, last_slot / ENTRIES_PER_DIR_BLOCK, 0, &last_number) < 0 ||
        !last_number) goto release_child;

    cache_block_t *block = cache_get(match.block);
    if (!block) goto release_child;
    int block_locked = fs_pin(block);
    cache_block_t *last_block = cache_get(last_number);
    if (!last_block) {
        fs_unpin(block, block_locked);
        goto release_child;
    }
    dir_entry_t *entry = &((dir_entry_t *)block->data)[match.slot];
    dir_entry_t *last = &((dir_entry_t *)last_block->data)[last_slot % ENTRIES_PER_DIR_BLOCK];
    *entry = *last;
    *last = (dir_entry_t){0};
    cache_mark_dirty(last_block);
    cache_mark_dirty(block);
    cache_release(last_block);
    fs_unpin(block, block_locked);

    parent.inode->size -= sizeof(dir_entry_t);
    cache_mark_dirty(parent.block);
    child.inode->type = FILE_TYPE_UNUSED;
    cache_mark_dirty(child.block);
    pending_unlink = match.inode;
    result = 0;

release_child:
    fs_unpin(child.block, child_locked);
done:
    fs_unpin(parent.block, parent_locked);
    if (result == 0) fs_reclaim_unlinked();
    return result;
}

int fs_flush(void) {
    FS_GUARD;
    int result = fs_reclaim_unlinked();
    cache_flush_all();
    return result;
}

/* Copy the first matching child name while its directory block is held. */
int fs_lookup_name_by_inode(inode_t *dir, uint32_t inode_index, char *name_buf, size_t buf_size) {
    if (!dir || dir->type != FILE_TYPE_DIRECTORY || !name_buf || !buf_size)
        return -1;

    uint32_t remaining = dir->size / sizeof(dir_entry_t);
    for (uint32_t index = 0; remaining; ++index) {
        uint32_t number;
        if (fs_map_block(dir, index, 0, &number) < 0 || !number) return -1;
        cache_block_t *block = cache_get(number);
        if (!block) return -1;

        dir_entry_t *entries = (dir_entry_t *)block->data;
        uint32_t count = remaining < ENTRIES_PER_DIR_BLOCK ? remaining : ENTRIES_PER_DIR_BLOCK;
        for (uint32_t slot = 0; slot < count; ++slot) {
            if (entries[slot].inode_index != inode_index) continue;
            char *name = entries[slot].filename;
            size_t len = 0;
            while (len < sizeof(entries[slot].filename) && name[len]) ++len;
            if (!len || len == sizeof(entries[slot].filename) ||
                strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
            if (len < buf_size) memcpy(name_buf, (void*)name, len + 1);
            cache_release(block);
            return len < buf_size ? 0 : -1;
        }
        cache_release(block);
        remaining -= count;
    }
    return -1;
}

int fs_build_full_path(const char *path, const char *cwd, char *path_buf, size_t buf_size) {
    if (!path || !*path || !path_buf || buf_size < 2) return -1;
    if (*path != '/' && (!cwd || *cwd != '/')) return -1;

    /* Walk backwards so components canceled by ".." never need buffer space. */
    const char *parts[] = {path, *path == '/' ? NULL : cwd};
    size_t start = buf_size - 1;
    size_t parents = 0;
    for (unsigned part = 0; part < 2 && parts[part]; ++part) {
        const char *base = parts[part];
        const char *cursor = base + strlen(base);
        while (cursor > base) {
            while (cursor > base && cursor[-1] == '/') --cursor;
            const char *end = cursor;
            while (cursor > base && cursor[-1] != '/') --cursor;
            size_t len = end - cursor;
            if (!len || (len == 1 && cursor[0] == '.')) continue;
            if (len == 2 && cursor[0] == '.' && cursor[1] == '.') {
                ++parents;
                continue;
            }
            if (parents) {
                --parents;
                continue;
            }
            if (len >= start) return -1;
            start -= len;
            memmove(path_buf + start, cursor, len);
            path_buf[--start] = '/';
        }
    }
    if (start == buf_size - 1) path_buf[--start] = '/';
    path_buf[buf_size - 1] = '\0';
    memmove(path_buf, path_buf + start, buf_size - start);
    return 0;
}
int fs_is_a_file(const char *path) {
    inode_handle_t handle;
    if (fs_lookup_inode(path, &handle) < 0) return 0;
    int result = handle.inode->type == FILE_TYPE_FILE;
    cache_release(handle.block);
    return result;
}
int fs_is_a_directory(const char *path) {
    inode_handle_t handle;
    if (fs_lookup_inode(path, &handle) < 0) return 0;
    int result = handle.inode->type == FILE_TYPE_DIRECTORY;
    cache_release(handle.block);
    return result;
}
