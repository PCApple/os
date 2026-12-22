#ifndef __KEY_H__
#define __KEY_H__ 
#include "print.h"
#include "io.h"
#include "circular_queue.h"

typedef struct held_keys {
    uint8_t hold_keys; //b0: lshift, b1 rshift, b2: lctrl, b3: rctrl, b4: lalt, b5: ralt, b6 lsuper, b7 rsuper
    uint8_t toggle_keys; // b0: caps, b1: numlock, b2: scrolllock
} held_keys_t;

void keyboard_handler();
int keyboard_read_key(char* out);
#endif