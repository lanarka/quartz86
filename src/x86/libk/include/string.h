#ifndef _LIBK_STRING_H
#define _LIBK_STRING_H
#include <stddef.h>

int    memcmp(const void *, const void *, size_t);
void  *memcpy(void *__restrict, const void *__restrict, size_t);
void  *memmove(void *, const void *, size_t);
void  *memset(void *, int, size_t);
size_t strlen(const char *);
char  *strchr(const char *, int);
char  *strcpy(char *, const char *);
char  *strncpy(char *, const char *, size_t);
char  *strcat(char *, const char *);
int    strcmp(const char *, const char *);
int    strncmp(const char *, const char *, size_t);
char  *strdup(const char *);
#endif
