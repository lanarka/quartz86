#ifndef KERNEL_MULTIBOOT_H
#define KERNEL_MULTIBOOT_H
#include <stdint.h>

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

#define MBI_FLAG_MEM         (1u << 0)
#define MBI_FLAG_CMDLINE     (1u << 2)
#define MBI_FLAG_MODS        (1u << 3)
#define MBI_FLAG_MMAP        (1u << 6)
#define MBI_FLAG_FRAMEBUFFER (1u << 12)

typedef struct multiboot_info {
    uint32_t flags;
    uint32_t mem_lower, mem_upper;
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count, mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length, mmap_addr;
    uint32_t drives_length, drives_addr;
    uint32_t config_table;
    uint32_t boot_loader_name;
    uint32_t apm_table;
    uint32_t vbe_control_info, vbe_mode_info;
    uint16_t vbe_mode, vbe_interface_seg, vbe_interface_off, vbe_interface_len;
    uint64_t framebuffer_addr;
    uint32_t framebuffer_pitch, framebuffer_width, framebuffer_height;
    uint8_t  framebuffer_bpp;
    uint8_t  framebuffer_type;        // 0 indexed, 1 direct RGB, 2 EGA text
    uint8_t  reserved_fb;             // the colour-info union is 2-aligned in GRUB's layout (offset 112)
    uint8_t  red_pos, red_size, green_pos, green_size, blue_pos, blue_size;   // type 1 only
} __attribute__((packed)) multiboot_info_t;

typedef struct multiboot_module {
    uint32_t mod_start, mod_end, string, reserved;
} __attribute__((packed)) multiboot_module_t;

typedef struct multiboot_mmap_entry {
    uint32_t size;
    uint64_t addr, len;
    uint32_t type;                    // 1 = available RAM
} __attribute__((packed)) multiboot_mmap_entry_t;
#endif
