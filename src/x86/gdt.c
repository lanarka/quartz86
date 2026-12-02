#include <kernel/cpu.h>
#include <stdint.h>

struct gdt_entry { uint16_t limit_low, base_low; uint8_t base_mid, access, flags, base_high; } __attribute__((packed));
struct gdt_ptr_s { uint16_t limit; uint32_t base; } __attribute__((packed));

static struct gdt_entry gdt[3] __attribute__((aligned(16)));
struct gdt_ptr_s gdt_ptr;
extern void flush_gdt(void);

static void set_entry(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t flags) {
    gdt[i].base_low = base & 0xFFFF;
    gdt[i].base_mid = (base >> 16) & 0xFF;
    gdt[i].base_high = (base >> 24) & 0xFF;
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].flags = ((limit >> 16) & 0x0F) | (uint8_t)(flags << 4);
    gdt[i].access = access;
}

void init_gdt(void) {
    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base = (uint32_t)(uintptr_t)gdt;
    set_entry(0, 0, 0, 0, 0);
    set_entry(1, 0, 0xFFFFFFFF, 0x9A, 0x0C);   // ring 0 code, 4 KiB granularity, 32-bit
    set_entry(2, 0, 0xFFFFFFFF, 0x92, 0x0C);   // ring 0 data
    flush_gdt();
}
