#include "include/keyboard_driver.h"
#include "include/io.h"
#include "include/circular_queue.h"

static circular_queue_t key_queue;

held_keys_t held_keys = {0, 0}; // Initialize held keys to 0
uint8_t kbd_US [128] =
{
    0,  27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',   
  '\t', /* <-- Tab */
  'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',     
    0, /* <-- control key */
  'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',  0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/',   0,
  '*',
    0,  /* Alt */
  ' ',  /* Space bar */
    0,  /* Caps lock */
    0,  /* 59 - F1 key ... > */
    0,   0,   0,   0,   0,   0,   0,   0,
    0,  /* < ... F10 */
    0,  /* 69 - Num lock*/
    0,  /* Scroll Lock */
    0,  /* Home key */
    0,  /* Up Arrow */
    0,  /* Page Up */
  '-',
    0,  /* Left Arrow */
    0,
    0,  /* Right Arrow */
  '+',
    0,  /* 79 - End key*/
    0,  /* Down Arrow */
    0,  /* Page Down */
    0,  /* Insert Key */
    0,  /* Delete Key */
    0,   0,   0,
    0,  /* F11 Key */
    0,  /* F12 Key */
    0,  /* All other keys are undefined */
};
char shift_up_table[128] = {
    
    0,  27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
  '\t',
  'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0,
  'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0, '|',
  'Z', 'X', 'C', 'V', 'B', 'N', 'M','<','>','?',
    0,
  '*',
    0,
  ' ',
};
char get_char() {
    if (inb(0x64) & 0x01) {
        uint8_t sc = inb(0x60);
        //printk("Scancode: %x\n", sc);
        if (sc == 0x2a)
        {
            // Left shift pressed
            held_keys.hold_keys |= (1 << 0); // Set left shift bit
            //printk("Left shift pressed\n");
            return 0;
        }
        else if (sc == 0x36)
        {
            // Right shift pressed
            held_keys.hold_keys |= (1 << 1); // Set right shift bit
            //printk("Right shift pressed\n");
            return 0;
        }
        else if (sc == 0xAA){
            held_keys.hold_keys &= ~(1 << 0); // Clear left shift bit
            //printk("Left shift released\n");
            return 0;
        }
        else if (sc == 0xB6){
            held_keys.hold_keys &= ~(1 << 1); // Clear right shift bit
            //printk("Right shift released\n");
            return 0;
        }
        else if (sc == 0x3A) {
            // Caps lock pressed
            held_keys.toggle_keys ^= (1 << 0); // Toggle caps lock bit
            return 0;
        }
        else {
            
            if (held_keys.toggle_keys & (1 << 0)) {
                // Caps lock is on
                if (sc >= 0 && sc < 128) {
                    char c = kbd_US[sc];
                    if (c >= 'a' && c <= 'z') {
                        if (held_keys.hold_keys & ((1 << 0) | (1 << 1))) {
                            return c; // Shift is held down, return lowercase
                        }
                        return c - ('a' - 'A'); // Convert to uppercase
                    }
                    return c;
                }
            }
            else if (held_keys.hold_keys & ((1 << 0) | (1 << 1))) {
                // Shift is held down
                if (sc >= 0 && sc < 128) {
                    return shift_up_table[sc];
                }
            }
            else {
                if (sc >= 0 && sc < 128) {
                    return kbd_US[sc];
                }
            }
        }
        
    }
    return 0;
}
void keyboard_handler() {
    char c = get_char();
    if ((uint8_t)c != 0) {
        cq_enqueue(&key_queue, (uint32_t)c);
    }
}

int keyboard_read_key(char* out) {
    if (out == NULL) {
        return -1; // Invalid output pointer
    }
    uint32_t output;
    if (cq_dequeue(&key_queue, &output) == 0) {
        *out = (char)output;
        return 0;
    }
    return -1;
}

int keyboard_init() {
    // Initialize the keyboard driver here
    if (cq_init(&key_queue, 128) != 0){
        return -1; // Failed to initialize the circular queue
    }
    return 0;

}