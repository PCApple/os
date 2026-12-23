#include "../include/terminal.h"
#include "../include/tests.h"
#include "../include/fs.h"
#include "../include/thread.h"
#include "../include/pit.h"

#define FILES_PER_WORKER 300

typedef struct {
    unsigned parity;
    unsigned created;
} worker_t;

static worker_t workers[2] = {{.parity = 1}, {.parity = 0}};
static unsigned finished;
static int overlapped;

static void report(const char *message) {
    uint32_t flags = irq_save();
    terminal_writestring(message);
    while (*message) outb(*message++, 0xe9);
    irq_restore(flags);
}

static void fail(const char *reason) {
    irq_save();
    report("FAIL: ");
    report(reason);
    report("\n");
    outl(0x11, 0xf4);
    for (;;) __asm__ volatile ("hlt");
}

static int verify_files(void) {
    static uint8_t seen[2 * FILES_PER_WORKER];
    int fd = fs_open("/");
    if (fd < 0) return 0;
    unsigned count = 0;
    int more;
    do {
        dir_entry_t entry;
        more = fs_readdir(fd, (char *)&entry);
        if (more < 0) break;
        entry.filename[MAX_FILENAME_LEN] = 0;
        const char *name = entry.filename;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (memcmp(entry.filename, "TFile", 5)) break;
        unsigned number = 0;
        const char *digit = name + 5;
        while (*digit >= '0' && *digit <= '9') {
            number = number * 10 + (*digit++ - '0');
            if (number >= sizeof(seen)) break;
        }
        if (*digit || digit == name + 5 || number >= sizeof(seen) || seen[number]) break;
        seen[number] = 1;
        ++count;
    } while (more);
    fs_close(fd);
    return more == 0 && count == sizeof(seen);
}

static void test_multi_fs(void *arg) {
    worker_t *worker = arg;
    char tid[12];
    itoa(tid, 'd', scheduler.current->tid);
    while (worker->created < FILES_PER_WORKER) {
        char path[20] = "/TFile";
        itoa(path + 6, 'd', 2 * worker->created + worker->parity);
        if (fs_create(path) < 0) fail(path);
        uint32_t flags = irq_save();
        ++worker->created;
        if (workers[0].created && workers[1].created &&
            workers[0].created < FILES_PER_WORKER && workers[1].created < FILES_PER_WORKER)
            overlapped = 1;
        if (worker->created % 50 == 0) {
            char count[12];
            itoa(count, 'd', worker->created);
            report("TID ");
            report(tid);
            report(worker->parity ? " (odd): " : " (even): ");
            report(count);
            report("/300 files\n");
        }
        irq_restore(flags);
        // Pace batches on fast hosts. Only the PIT can preempt a worker.
        if (worker->created % 25 == 0) __asm__ volatile ("hlt" ::: "memory");
    }
    uint32_t flags = irq_save();
    unsigned last = ++finished == 2;
    irq_restore(flags);
    if (!last) return;
    if (!overlapped) fail("workers ran sequentially");
    if (fs_flush() < 0 || !verify_files()) fail("directory verification");
    report("PASS: both workers made progress before either finished\n");
    report("600/600 files verified, 2/2 workers complete\n");
    outl(0x10, 0xf4);
}

void run_thread_fs_test(void) {
    terminal_clear();
    report("Two filesystem workers | PIT 20 Hz | scratch disk\n");
    if (fs_init(1) < 0) fail("filesystem init");
    for (unsigned i = 0; i < 2; ++i) {
        thread_args_t args = {.c = 5 + i, .t = 20, .args = &workers[i]};
        if (thread_create(test_multi_fs, &args) < 0) fail("thread creation");
    }
    if (pit_init(20) < 0) fail("PIT init");
    IRQ_clear_mask(0);
    scheduler_run();
    fail("scheduler returned");
}
