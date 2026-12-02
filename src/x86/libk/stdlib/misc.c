#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>

__attribute__((__noreturn__)) void abort(void) {
    kprintf("kernel panic: abort()\n");
    __asm__ volatile ("cli");
    for (;;) __asm__ volatile ("hlt");
}

// rand()/srand(): 32-bit xorshift, good enough for a VM's OP_RAND
static uint32_t rng_state = 0x2545F491u;
void srand(unsigned int seed) { rng_state = seed ? seed : 0x2545F491u; }
int rand(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return (int)(x & RAND_MAX);
}

int atoi(const char *s) {
    int sign = 1, v = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return sign * v;
}

unsigned long strtoul(const char *s, char **end, int base) {
    unsigned long v = 0;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if (base == 0) base = (s[0] == '0') ? 8 : 10;
    for (;; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned long)base + (unsigned long)d;
    }
    if (end) *end = (char *)s;
    return v;
}
