#include "../include/mem.h"
#include "../include/gdt.h"
#include "../include/int.h"


void __real_keyboard_handler(void);
static volatile unsigned interrupts;
static unsigned passed, total;

void terminal_writestring(const char *s) {
    while (*s) outb(*s++, 0xe9);
}

static void finish(unsigned status) {
    outl(status, 0xf4);
    for (;;) __asm__ volatile ("cli; hlt");
}

void scheduler_handle_tick(void) {
    terminal_writestring("Unexpected IRQ0\n");
    finish(0x11);
}

void __wrap_keyboard_handler(void) {
    __real_keyboard_handler();
    ++interrupts;
}

static void send(uint8_t code) {
    unsigned before = interrupts;
    /* QEMU's i8042 command D2 puts one byte in the keyboard output buffer. */
    outb(0xd2, 0x64);
    outb(code, 0x60);
    __asm__ volatile ("sti" ::: "memory");
    for (unsigned i = 0; i < 100000 && interrupts == before; ++i)
        __asm__ volatile ("pause");
    irq_save();
    if (interrupts != before + 1) {
        terminal_writestring("IRQ1 delivery failed\n");
        finish(0x11);
    }
}

static void report(const char *name, int ok) {
    ++total;
    if (ok) ++passed;
    terminal_writestring(ok ? "PASS: " : "FAIL: ");
    terminal_writestring(name);
    terminal_writestring("\n");
}

/* Reserve guard bytes so even an oversized driver write stays in the fixture. */
typedef union { uint32_t word; char bytes[4]; } sample_t;

static int matches(const char *expected) {
    sample_t sample;
    int ok = 1;
    while (*expected) {
        if (keyboard_read_key(sample.bytes) || sample.bytes[0] != *expected) ok = 0;
        ++expected;
    }
    while (keyboard_read_key(sample.bytes) == 0) ok = 0;
    return ok;
}

static void sequence(const char *name, const char *codes, const char *expected) {
    while (*codes) send((uint8_t)*codes++);
    report(name, matches(expected));
}

static void number(unsigned n) {
    if (n >= 10) number(n / 10);
    outb('0' + n % 10, 0xe9);
}

void init(unsigned magic, multiboot_info_t *info) {
    irq_save();
    if (magic != 0x2badb002 || gdt_init() || mem_init(info) <= 0) {
        terminal_writestring("Keyboard guest initialization failed\n");
        finish(0x11);
    }
    PIC_init();
    PIC_disable();
    idt_init();
    keyboard_init();
    IRQ_clear_mask(1);

    sample_t sample = {.word = 0x55555555};
    report("empty read preserves output", keyboard_read_key(sample.bytes) == -1 &&
           sample.word == 0x55555555);
    send(0x1e);
    report("one byte per read", keyboard_read_key(sample.bytes) == 0 &&
           sample.bytes[0] == 'a' && sample.bytes[1] == 'U' &&
           sample.bytes[2] == 'U' && sample.bytes[3] == 'U');
    send(0x9e);
    report("release produces no character", matches(""));
    send(0x30);
    int rejected = keyboard_read_key(NULL) == -1;
    report("null destination preserves pending key", matches("b") && rejected);
    sequence("FIFO and releases", "\x1e\x9e\x30\xb0\x2e\xae", "abc");
    sequence("typematic repeats", "\x1e\x1e\x1e\x9e", "aaa");
    sequence("space, tab, backspace, enter", "\x39\x0f\x0e\x1c", " \t\b\n");
    sequence("unmapped keys", "\x3b\xbb\x7f\xff", "");
    sequence("left Shift and release", "\x2a\x1e\xaa\x1e", "Aa");
    sequence("right Shift and symbols", "\x36\x02\x35\xb6\x02", "!?1");
    sequence("independent Shift keys", "\x2a\x36\xaa\x30\xb6\x30", "Bb");
    sequence("Caps Lock toggles", "\x3a\xba\x1e\x3a\xba\x1e", "Aa");
    sequence("Caps Lock leaves punctuation alone", "\x3a\xba\x02\x35\x3a\xba", "1/");
    sequence("Shift reverses Caps Lock letters", "\x3a\xba\x2a\x1e\xaa\x3a\xba", "a");

    for (unsigned i = 0; i < 128; ++i) send(i % 2 ? 0x30 : 0x1e);
    send(0x2e);
    int ok = 1;
    for (unsigned i = 0; i < 128; ++i)
        if (keyboard_read_key(sample.bytes) || sample.bytes[0] != (i % 2 ? 'b' : 'a')) ok = 0;
    report("128 keys wrap in FIFO order and drop overflow", matches("") && ok);
    sequence("queue usable after draining", "\x2e\xae", "c");

    number(passed);
    terminal_writestring("/");
    number(total);
    terminal_writestring(" complete\n");
    finish(passed == total ? 0x10 : 0x11);
}
