#ifndef _LIBK_STDIO_H
#define _LIBK_STDIO_H
#include <stdarg.h>
#include <stddef.h>

#define EOF (-1)

int kprintf(const char *__restrict, ...) __attribute__((format(printf, 1, 2)));
int printf(const char *__restrict, ...)  __attribute__((format(printf, 1, 2)));
int vprintf(const char *__restrict, va_list);
int snprintf(char *, size_t, const char *__restrict, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *, size_t, const char *__restrict, va_list);
int putchar(int);
int puts(const char *);

// stderr/stdout don't exist - everything goes to the serial port + the kernel log.
// These exist only so the VM sources keep reading the way they did on a hosted libc.
#define fprintf(stream, ...) printf(__VA_ARGS__)
#define fflush(stream)       ((void)0)
#define stdout ((void *)0)
#define stderr ((void *)0)
#endif
