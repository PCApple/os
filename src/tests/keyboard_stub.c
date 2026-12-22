#include "../include/keyboard_driver.h"

/* Live scheduler tests unmask only IRQ0. Fail if IRQ1 reaches the dispatcher. */
void keyboard_handler(void) {
    __builtin_trap();
}
