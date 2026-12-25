#ifndef UTILS_H
#define UTILS_H

#include <stdint.h>
#include <stddef.h>

int ceiling(int numerator, int denominator);
int memcmp(void *s1, void *s2, uint32_t n);
int memset(void* source, int value, uint32_t n);
int memcpy(void* dest, void* src, uint32_t n);
int memmove(void* dest, const void* src, uint32_t n);

static inline uint32_t irq_save(void) {
    uint32_t flags;
    __asm__ volatile (
        "pushfl; popl %0; cli"
        : "=r"(flags)
        :
        : "memory"
    );
    return flags;
}

static inline void irq_restore(uint32_t flags) {
    __asm__ volatile (
        "pushl %0; popfl"
        :
        : "r"(flags)
        : "memory", "cc"
    );
}

#endif
