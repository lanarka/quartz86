#ifndef KERNEL_FB_H
#define KERNEL_FB_H
#include <stdint.h>

typedef struct {
    uint8_t  *addr;
    uint32_t  width, height, pitch;
    uint8_t   bpp;                       // 16, 24 or 32
    uint8_t   rpos, rsize, gpos, gsize, bpos, bsize;
    const char *source;                  // "GRUB/VBE" or "Bochs VBE (BGA)"
} fb_info_t;

int fb_init(fb_info_t *fb);              // 1 on success: boot loader framebuffer, else BGA fallback
#endif
