#include <string.h>
#include <stdlib.h>
#include <stdint.h>

void *memcpy(void *__restrict d, const void *__restrict s, size_t n) {
    void *ret = d;
    // rep movsl for the bulk, rep movsb for the tail: plenty fast for a framebuffer blitter
    size_t words = n >> 2;
    __asm__ volatile ("cld; rep movsl" : "+D"(d), "+S"(s), "+c"(words) : : "memory");
    size_t tail = n & 3;
    __asm__ volatile ("rep movsb" : "+D"(d), "+S"(s), "+c"(tail) : : "memory");
    return ret;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dp = d; const unsigned char *sp = s;
    if (dp == sp || n == 0) return d;
    if (dp < sp || dp >= sp + n) return memcpy(d, s, n);
    while (n--) dp[n] = sp[n];
    return d;
}

void *memset(void *d, int v, size_t n) {
    void *ret = d;
    uint32_t pat = (uint8_t)v; pat |= pat << 8; pat |= pat << 16;
    size_t words = n >> 2;
    __asm__ volatile ("cld; rep stosl" : "+D"(d), "+c"(words) : "a"(pat) : "memory");
    size_t tail = n & 3;
    __asm__ volatile ("rep stosb" : "+D"(d), "+c"(tail) : "a"(pat) : "memory");
    return ret;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; }
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)); return r; }
char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        if (!a[i]) return 0;
    }
    return 0;
}
char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}
