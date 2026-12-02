// Boundary-tag heap with an explicit free list and immediate coalescing.
// 16-byte header keeps every payload 16-byte aligned. No locking: the kernel
// never allocates from an interrupt handler.
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

#define MAGIC_USED 0xA110C8EDu
#define MAGIC_FREE 0xF4EEB10Cu
#define MIN_BLOCK  32u

typedef struct hdr {
    uint32_t size;       // whole block, header included, multiple of 16
    uint32_t prev_size;  // size of the physically previous block, 0 if first
    uint32_t magic;
    uint32_t pad;
} hdr_t;

typedef struct fnode {   // lives in the payload of a free block
    struct hdr *next, *prev;
} fnode_t;

static uint8_t *heap_lo, *heap_hi;
static hdr_t *free_head;
static size_t free_bytes;

static inline fnode_t *node(hdr_t *h) { return (fnode_t *)(h + 1); }
static inline hdr_t *phys_next(hdr_t *h) {
    uint8_t *n = (uint8_t *)h + h->size;
    return n < heap_hi ? (hdr_t *)n : NULL;
}
static inline hdr_t *phys_prev(hdr_t *h) {
    return h->prev_size ? (hdr_t *)((uint8_t *)h - h->prev_size) : NULL;
}

static void list_insert(hdr_t *h) {
    h->magic = MAGIC_FREE;
    node(h)->prev = NULL;
    node(h)->next = free_head;
    if (free_head) node(free_head)->prev = h;
    free_head = h;
    free_bytes += h->size;
}
static void list_remove(hdr_t *h) {
    fnode_t *n = node(h);
    if (n->prev) node(n->prev)->next = n->next; else free_head = n->next;
    if (n->next) node(n->next)->prev = n->prev;
    free_bytes -= h->size;
}

void heap_init(void *start, size_t size) {
    uintptr_t lo = ((uintptr_t)start + 15) & ~(uintptr_t)15;
    uintptr_t hi = ((uintptr_t)start + size) & ~(uintptr_t)15;
    heap_lo = (uint8_t *)lo; heap_hi = (uint8_t *)hi;
    free_head = NULL; free_bytes = 0;
    if (hi - lo < MIN_BLOCK) return;
    hdr_t *h = (hdr_t *)lo;
    h->size = (uint32_t)(hi - lo);
    h->prev_size = 0;
    list_insert(h);
}

size_t heap_free_bytes(void) { return free_bytes; }

void *malloc(size_t n) {
    if (n == 0) n = 1;
    if (n > 0x7FFFFFF0u) return NULL;
    uint32_t need = (uint32_t)((n + 15) & ~(size_t)15) + sizeof(hdr_t);
    if (need < MIN_BLOCK) need = MIN_BLOCK;

    for (hdr_t *h = free_head; h; h = node(h)->next) {
        if (h->size < need) continue;
        list_remove(h);
        if (h->size - need >= MIN_BLOCK) {          // split
            hdr_t *rest = (hdr_t *)((uint8_t *)h + need);
            rest->size = h->size - need;
            rest->prev_size = need;
            h->size = need;
            hdr_t *after = phys_next(rest);
            if (after) after->prev_size = rest->size;
            list_insert(rest);
        }
        h->magic = MAGIC_USED;
        return h + 1;
    }
    return NULL;
}

void free(void *p) {
    if (!p) return;
    hdr_t *h = (hdr_t *)p - 1;
    if ((uint8_t *)h < heap_lo || (uint8_t *)h >= heap_hi || h->magic != MAGIC_USED) {
        kprintf("free(%p): invalid or double free\n", p);
        return;
    }
    hdr_t *nx = phys_next(h);
    if (nx && nx->magic == MAGIC_FREE) {
        list_remove(nx);
        h->size += nx->size;
    }
    hdr_t *pv = phys_prev(h);
    if (pv && pv->magic == MAGIC_FREE) {
        list_remove(pv);
        pv->size += h->size;
        h = pv;
    }
    nx = phys_next(h);
    if (nx) nx->prev_size = h->size;
    list_insert(h);
}

void *calloc(size_t a, size_t b) {
    if (b && a > 0x7FFFFFF0u / b) return NULL;
    size_t n = a * b;
    void *p = malloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    if (n == 0) { free(p); return NULL; }
    hdr_t *h = (hdr_t *)p - 1;
    size_t have = h->size - sizeof(hdr_t);
    if (n <= have) return p;
    void *q = malloc(n);
    if (!q) return NULL;
    memcpy(q, p, have);
    free(p);
    return q;
}
