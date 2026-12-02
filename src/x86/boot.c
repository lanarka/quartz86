// Boot-loader handoff: copy what we need out of the Multiboot structures, then carve the heap out of
// the largest piece of RAM that is not occupied by the kernel image or the modules (program/disks).
#include <kernel/boot.h>
#include <kernel/cpu.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

boot_info_t boot_info;

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (src) for (; src[i] && i + 1 < cap; i++) dst[i] = src[i];
    dst[i] = 0;
}

void boot_parse(const multiboot_info_t *mbi) {
    memset(&boot_info, 0, sizeof(boot_info));
    boot_info.boot_device = mbi->boot_device;

    if (mbi->flags & MBI_FLAG_CMDLINE) copy_str(boot_info.cmdline, sizeof(boot_info.cmdline), (const char *)(uintptr_t)mbi->cmdline);

    if (mbi->flags & MBI_FLAG_MODS) {
        const multiboot_module_t *m = (const multiboot_module_t *)(uintptr_t)mbi->mods_addr;
        for (uint32_t i = 0; i < mbi->mods_count && boot_info.module_count < BOOT_MAX_MODULES; i++) {
            boot_module_t *o = &boot_info.modules[boot_info.module_count++];
            o->start = m[i].mod_start; o->end = m[i].mod_end;
            copy_str(o->name, sizeof(o->name), (const char *)(uintptr_t)m[i].string);
        }
    }

    if (mbi->flags & MBI_FLAG_MMAP) {
        uint32_t p = mbi->mmap_addr, end = mbi->mmap_addr + mbi->mmap_length;
        while (p < end && boot_info.ram_count < BOOT_MAX_MMAP) {
            const multiboot_mmap_entry_t *e = (const multiboot_mmap_entry_t *)(uintptr_t)p;
            if (e->type == 1) {
                uint64_t a = e->addr, b = e->addr + e->len;
                if (a < 0x100000) a = 0x100000;          // never touch the first MiB (BIOS data, EBDA, VGA)
                if (b > 0xFFFFF000ull) b = 0xFFFFF000ull; // 32-bit kernel
                if (b > a) { boot_info.ram[boot_info.ram_count].addr = a; boot_info.ram[boot_info.ram_count].len = b - a; boot_info.ram_count++; }
            }
            p += e->size + 4;
        }
    } else if (mbi->flags & MBI_FLAG_MEM) {
        boot_info.ram[0].addr = 0x100000;
        boot_info.ram[0].len = (uint64_t)mbi->mem_upper * 1024;
        boot_info.ram_count = 1;
    }

    if ((mbi->flags & MBI_FLAG_FRAMEBUFFER) && mbi->framebuffer_type == 1 && mbi->framebuffer_addr < 0xFFFFFFFFull) {
        boot_info.has_fb = 1;
        boot_info.fb_addr = mbi->framebuffer_addr;
        boot_info.fb_pitch = mbi->framebuffer_pitch;
        boot_info.fb_width = mbi->framebuffer_width;
        boot_info.fb_height = mbi->framebuffer_height;
        boot_info.fb_bpp = mbi->framebuffer_bpp;
        boot_info.rpos = mbi->red_pos;   boot_info.rsize = mbi->red_size;
        boot_info.gpos = mbi->green_pos; boot_info.gsize = mbi->green_size;
        boot_info.bpos = mbi->blue_pos;  boot_info.bsize = mbi->blue_size;
    }
}

// ---- heap placement -----------------------------------------------------------------------------
typedef struct { uint64_t lo, hi; } range_t;
#define MAX_RANGES 24

static int cut(range_t *r, int n, uint64_t lo, uint64_t hi) {   // remove [lo,hi) from every range
    for (int i = 0; i < n; i++) {
        if (hi <= r[i].lo || lo >= r[i].hi) continue;
        range_t a = { r[i].lo, lo > r[i].lo ? lo : r[i].lo };
        range_t b = { hi < r[i].hi ? hi : r[i].hi, r[i].hi };
        int have_a = a.hi > a.lo, have_b = b.hi > b.lo;
        if (have_a && have_b) { if (n < MAX_RANGES) { r[i] = a; r[n++] = b; } else r[i] = a.hi - a.lo > b.hi - b.lo ? a : b; }
        else if (have_a) r[i] = a;
        else if (have_b) r[i] = b;
        else { r[i] = r[--n]; i--; }
    }
    return n;
}

void mem_init(void) {
    range_t r[MAX_RANGES]; int n = 0;
    for (int i = 0; i < boot_info.ram_count && n < MAX_RANGES; i++) {
        r[n].lo = boot_info.ram[i].addr; r[n].hi = boot_info.ram[i].addr + boot_info.ram[i].len; n++;
    }
    n = cut(r, n, 0, (uint64_t)(uintptr_t)_kernel_end);
    for (int i = 0; i < boot_info.module_count; i++)
        n = cut(r, n, boot_info.modules[i].start & ~0xFFFull, ((uint64_t)boot_info.modules[i].end + 0xFFF) & ~0xFFFull);

    int best = -1;
    for (int i = 0; i < n; i++) if (best < 0 || r[i].hi - r[i].lo > r[best].hi - r[best].lo) best = i;
    if (best < 0 || r[best].hi - r[best].lo < 0x100000) { kprintf("mem: no usable RAM found!\n"); abort(); }

    uint64_t lo = (r[best].lo + 0xFFF) & ~0xFFFull;
    heap_init((void *)(uintptr_t)lo, (size_t)(r[best].hi - lo));
    kprintf("mem: heap %u MiB at 0x%08x\n", (uint32_t)((r[best].hi - lo) >> 20), (uint32_t)lo);
}
