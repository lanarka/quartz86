#ifndef KERNEL_BOOT_H
#define KERNEL_BOOT_H
#include <stdint.h>
#include <stddef.h>
#include <kernel/multiboot.h>

#define BOOT_MAX_MODULES 8
#define BOOT_MAX_MMAP    32

typedef struct {
    uint32_t start, end;
    char     name[96];
} boot_module_t;

typedef struct {
    uint64_t addr, len;
} boot_region_t;

// Everything the kernel needs from the bootloader, copied into kernel memory at the very start
// so the heap can later be placed on top of wherever GRUB happened to leave its own structures.
typedef struct {
    char            cmdline[512];
    boot_module_t   modules[BOOT_MAX_MODULES];
    int             module_count;
    boot_region_t   ram[BOOT_MAX_MMAP];      // type-1 (usable) regions only
    int             ram_count;
    uint32_t        boot_device;
    int             has_fb;                  // linear RGB framebuffer handed over by the loader
    uint64_t        fb_addr;
    uint32_t        fb_pitch, fb_width, fb_height;
    uint8_t         fb_bpp, rpos, rsize, gpos, gsize, bpos, bsize;
} boot_info_t;

extern boot_info_t boot_info;
extern uint8_t _kernel_end[];

void boot_parse(const multiboot_info_t *mbi);
void mem_init(void);                         // builds the heap from boot_info.ram minus kernel/modules
#endif
