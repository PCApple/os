# Paths are relative to src/. Add or remove files here to select kernel sources.
# Keep legacy filesystem implementations excluded while fs.c is in use.
C_SOURCES := \
    init.c \
    mem.c \
    mutex.c \
    semaphore.c \
    print.c \
    terminal.c \
    shell.c \
    programs.c \
    programs/cd.c \
    programs/clear.c \
    programs/echo.c \
    programs/help.c \
    programs/ps.c \
    programs/ls.c \
    programs/mkdir.c \
    circular_queue.c \
    strings.c \
    int.c \
    keyboard_driver.c \
    pic.c \
    pit.c \
    thread.c \
    scheduler.c \
    heap.c \
    ide.c \
    gdt.c \
    utils.c \
    tests.c \
    tests/block_cache.c \
    tests/disk_fixture.c \
    tests/filesystem.c \
    tests/scheduler_cases.c \
    tests/scheduler_fixture.c \
    block_cache.c \
    disk.c \
    fs.c

ASM_SOURCES := \
    asm/boot.S \
    asm/int_table.S \
    asm/cxt_switch.S \
    asm/lgdt.S
