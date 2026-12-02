// Physical framebuffer discovery. Normally GRUB sets a VBE mode (see the Multiboot header in boot.s)
// and tells us where the linear framebuffer is. If the loader did not give us one (e.g. QEMU's own
// -kernel loader), try the Bochs/QEMU "BGA" VBE-extension registers as a fallback.
#include <kernel/boot.h>
#include <kernel/fb.h>
#include <kernel/io.h>
#include <stdio.h>

#ifndef VIDEO_W
#define VIDEO_W 1280
#endif
#ifndef VIDEO_H
#define VIDEO_H 1024
#endif

#define BGA_INDEX 0x1CE
#define BGA_DATA  0x1CF
static void bga_w(uint16_t i, uint16_t v) { outw(BGA_INDEX, i); outw(BGA_DATA, v); }
static uint16_t bga_r(uint16_t i) { outw(BGA_INDEX, i); return inw(BGA_DATA); }

static uint32_t pci_read32(int bus, int slot, int fn, int off) {
    outl(0xCF8, 0x80000000u | (uint32_t)(bus << 16) | (uint32_t)(slot << 11) | (uint32_t)(fn << 8) | (uint32_t)(off & 0xFC));
    return inl(0xCFC);
}

static int bga_init(fb_info_t *fb) {
    uint16_t id = bga_r(0);
    if (id < 0xB0C0 || id > 0xB0CF) return 0;

    uint32_t lfb = 0;                       // the LFB is BAR0 of the VGA PCI function
    for (int bus = 0; bus < 8 && !lfb; bus++)
        for (int slot = 0; slot < 32 && !lfb; slot++) {
            uint32_t v = pci_read32(bus, slot, 0, 0);
            if (v == 0xFFFFFFFFu) continue;
            if ((v & 0xFFFF) == 0x1234 || (v & 0xFFFF) == 0x80EE || (v & 0xFFFF) == 0x15AD) {
                uint32_t cls = pci_read32(bus, slot, 0, 8) >> 24;
                if (cls != 0x03) continue;  // display controller
                uint32_t bar = pci_read32(bus, slot, 0, 0x10);
                if (!(bar & 1)) lfb = bar & ~0xFu;
            }
        }
    if (!lfb) return 0;

    bga_w(4, 0);                            // disable
    bga_w(1, VIDEO_W); bga_w(2, VIDEO_H); bga_w(3, 32);
    bga_w(4, 0x01 | 0x40);                  // enable + linear framebuffer
    if (bga_r(1) != VIDEO_W || bga_r(2) != VIDEO_H) return 0;

    fb->addr = (uint8_t *)(uintptr_t)lfb;
    fb->width = VIDEO_W; fb->height = VIDEO_H; fb->pitch = VIDEO_W * 4; fb->bpp = 32;
    fb->rpos = 16; fb->rsize = 8; fb->gpos = 8; fb->gsize = 8; fb->bpos = 0; fb->bsize = 8;
    fb->source = "Bochs VBE (BGA)";
    return 1;
}

int fb_init(fb_info_t *fb) {
    if (boot_info.has_fb) {
        fb->addr = (uint8_t *)(uintptr_t)boot_info.fb_addr;
        fb->width = boot_info.fb_width; fb->height = boot_info.fb_height; fb->pitch = boot_info.fb_pitch;
        fb->bpp = boot_info.fb_bpp;
        if (fb->bpp > 100) fb->bpp /= 10;       // some firmwares report 24 bpp as 240
        fb->rpos = boot_info.rpos; fb->rsize = boot_info.rsize;
        fb->gpos = boot_info.gpos; fb->gsize = boot_info.gsize;
        fb->bpos = boot_info.bpos; fb->bsize = boot_info.bsize;
        fb->source = "GRUB/VBE";
        if ((fb->bpp == 32 || fb->bpp == 24) && (fb->rsize != 8 || fb->gsize != 8 || fb->bsize != 8)) {
            // colour-field layout looks bogus: assume the universal BGR(X) arrangement
            fb->rpos = 16; fb->rsize = 8; fb->gpos = 8; fb->gsize = 8; fb->bpos = 0; fb->bsize = 8;
        }
        kprintf("fb: pitch=%u r=%u/%u g=%u/%u b=%u/%u\n", fb->pitch, fb->rpos, fb->rsize, fb->gpos, fb->gsize, fb->bpos, fb->bsize);
        if (fb->bpp == 16 || fb->bpp == 24 || fb->bpp == 32) return 1;
        kprintf("fb: unsupported depth %u bpp\n", fb->bpp);
    }
    return bga_init(fb);
}
