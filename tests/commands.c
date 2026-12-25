/* Run with make -C tests commands. Only the disk, allocator and terminal are fake. */
#include "runner.h"
#include "../src/include/shell.h"

shell_t shell;
static cache_block_t cache_storage[CACHE_SIZE];
static uint8_t sectors[512][BLOCK_SIZE];
static char output[1024];
static size_t used;

void *mem_kalloc(size_t size) {
    CHECK(size == sizeof(cache_storage));
    return cache_storage;
}

disk_status_t disk_get_info(uint8_t drive, disk_info_t *info) {
    CHECK(drive == 1);
    *info = (disk_info_t){HOST_TEST_COUNT(sectors), BLOCK_SIZE, 1, 1};
    return DISK_OK;
}

disk_status_t disk_read(uint8_t drive, uint32_t lba, uint8_t *buffer) {
    CHECK(drive == 1 && lba < HOST_TEST_COUNT(sectors));
    memcpy(buffer, sectors[lba], BLOCK_SIZE);
    return DISK_OK;
}

disk_status_t disk_write(uint8_t drive, uint32_t lba, const uint8_t *buffer) {
    CHECK(drive == 1 && lba < HOST_TEST_COUNT(sectors));
    memmove(sectors[lba], buffer, BLOCK_SIZE);
    return DISK_OK;
}

void terminal_putchar(char c) {
    CHECK(used + 1 < sizeof(output));
    output[used++] = c;
    output[used] = 0;
}

void terminal_writestring(const char *s) {
    while (*s) terminal_putchar(*s++);
}

static void prepare(void) {
    memset(sectors, 0, sizeof(sectors));
    cache_init(1);
    CHECK(fs_format(1) == 0);
    CHECK(fs_mkdir("/home") == 0);
    CHECK(fs_mkdir("/home/user") == 0);
    CHECK(fs_mkdir("/etc") == 0);
    CHECK(fs_create("/home/file") == 0);
    CHECK(fs_flush() == 0);
    strncpy(shell.cwd, "/home", sizeof(shell.cwd));
}

typedef int (*command_t)(int, char **);

static int run(command_t command, char *arg) {
    char *argv[] = {command == cd ? "cd" : command == ls ? "ls" : "mkdir", arg, NULL};
    used = 0;
    output[0] = 0;
    int status = command(arg ? 2 : 1, argv);
    CHECK(fs_close(0) == -1); /* No command may leave its first fd open. */
    return status;
}

static void cd_child(unsigned i) {
    CHECK(run(cd, i ? "/home/user" : "user") == 0);
    CHECK(strcmp(shell.cwd, "/home/user") == 0);
}

static void cd_shorter(unsigned i) {
    CHECK(run(cd, i ? "../home/../etc" : "..") == 0);
    CHECK(strcmp(shell.cwd, i ? "/etc" : "/") == 0);
}

static void cd_reject(unsigned i) {
    char *args[] = {NULL, "", "missing", "file"};
    CHECK(run(cd, args[i]) < 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void list_home(unsigned i) {
    char *args[] = {"/home", ".", NULL};
    CHECK(run(ls, args[i]) == 0);
    CHECK(strcmp(output, ".\n..\nuser\nfile\n") == 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void list_child(unsigned i) {
    CHECK(run(ls, i ? "../etc" : "user") == 0);
    CHECK(strcmp(output, ".\n..\n") == 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void list_reject(unsigned i) {
    CHECK(run(ls, i ? "file" : "missing") < 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void create_directory(unsigned i) {
    char *args[] = {"new", "/home/new", "../home/user/../new"};
    CHECK(run(mkdir, args[i]) == 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
    cache_init(1); /* Discard dirty cache entries without flushing. */
    int fd = fs_open("/home/new/");
    CHECK(fd >= 0);
    CHECK(fs_close(fd) == 0);
}

static void mkdir_reject(unsigned i) {
    char *args[] = {NULL, "", "user", "missing/new", "file/new", "abcdefghijklmn"};
    CHECK(run(mkdir, args[i]) < 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void extra_args(unsigned i) {
    command_t commands[] = {cd, ls, mkdir};
    char *argv[] = {"command", "user", "extra", NULL};
    CHECK(commands[i](3, argv) < 0);
    CHECK(strcmp(shell.cwd, "/home") == 0);
}

static void workflow(unsigned unused) {
    (void)unused;
    CHECK(run(mkdir, "projects") == 0);
    CHECK(run(cd, "projects") == 0);
    CHECK(strcmp(shell.cwd, "/home/projects") == 0);
    CHECK(run(mkdir, "src") == 0);
    CHECK(run(ls, ".") == 0);
    CHECK(strcmp(output, ".\n..\nsrc\n") == 0);
}

int main(void) {
    static const host_test_group_t groups[] = {
        {"cd child (relative, absolute)", cd_child, 2},
        {"cd shorter (parent, mixed path)", cd_shorter, 2},
        {"cd rejects (missing argument, empty, missing directory, file)", cd_reject, 4},
        {"ls home (absolute, dot, no argument)", list_home, 3},
        {"ls relative (child, sibling)", list_child, 2},
        {"ls rejects (missing, file)", list_reject, 2},
        {"mkdir survives cache reset (relative, absolute, mixed)", create_directory, 3},
        {"mkdir rejects (missing argument, empty, duplicate, missing parent, file parent, long name)", mkdir_reject, 6},
        {"extra arguments (cd, ls, mkdir)", extra_args, 3},
        {"mkdir then cd then mkdir then ls", workflow, 1},
    };
    return host_run_groups(groups, HOST_TEST_COUNT(groups), prepare);
}
