#ifndef _LIBK_STDLIB_H
#define _LIBK_STDLIB_H
#include <stddef.h>

#define RAND_MAX 0x7FFFFFFF

__attribute__((__noreturn__)) void abort(void);

void  heap_init(void *start, size_t size);
size_t heap_free_bytes(void);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void  free(void *);

int          rand(void);
void         srand(unsigned int);
int          atoi(const char *);
unsigned long strtoul(const char *, char **, int);
#endif
