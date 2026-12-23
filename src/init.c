#include "include/terminal.h"
#include "include/multiboot.h"
#include "include/mem.h"
#include "include/print.h"
#include "include/scheduler.h"
#include "include/thread.h"
#include "include/gdt.h"
#include "include/ide.h"
#include "include/block_cache.h"
#include "include/shell.h"
#include "include/int.h"
#include "include/pit.h"
#include "include/keyboard_driver.h"
#include "include/programs.h"

void init(unsigned int magic_num, multiboot_info_t* binfo) {
  multiboot_info_t* mmap = binfo;
  terminal_initialize();
  if (magic_num != 0x2BADB002){
    printk("ERROR: invalid magic_num");
    goto halt;
  }
  gdt_init();
  printk("GDT initialized\n");
  printk("Terminal initialized\n");
  int mem_ret = mem_init(mmap);
  if (mem_ret < 0) {
    printk("Memory initialization failed\n");
    goto halt;
  }
  printk("Memory initialization succeeded: total pages = %d\n", mem_ret);
  ide_initialize(0x1F0, 0x3F6, 0x170, 0x376, 0x0);
  printk("IDE initialized\n");
  PIC_init();
  PIC_disable();  // Keep hardware IRQs masked until the scheduler is ready.
  printk("PIC initialized\n");
  idt_init();
  program_init();
  //printk("IDT initialized\n");
  

  if (thread_init() < 0 || scheduler_init() < 0) {
    printk("Scheduler initialization failed\n");
    goto halt;
  }
#ifdef THREAD_FS_TEST
  run_thread_fs_test();
#else
  cache_init(1);
  printk("Block cache initialized\n");
  //run_kernel_tests();
  if (pit_init(SCHEDULER_TICK_HZ) < 0) {
    printk("PIT initialization failed\n");
    goto halt;
  }
  printk("Scheduler timer: %d Hz (%d ms per tick)\n",
         SCHEDULER_TICK_HZ, 1000 / SCHEDULER_TICK_HZ);
  if (keyboard_init() < 0) {
    printk("Keyboard driver failed\n");
    goto halt;

  };
  terminal_clear();
  int ret = shell_init();
  if (ret < 0) {
    printk("Shell initialization failed\n");
    goto halt;
  }
  printk("Shell initialized\n");
  IRQ_clear_mask(0);
  IRQ_clear_mask(1);
  scheduler_run();
  // With only idle ready, scheduler_run returns on the boot stack.
halt:
  for (;;) __asm__ volatile ("hlt");
#endif
}
