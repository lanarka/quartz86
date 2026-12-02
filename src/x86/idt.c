#include <kernel/cpu.h>
#include <kernel/io.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { uint16_t lo; uint16_t sel; uint8_t zero, attr; uint16_t hi; } __attribute__((packed)) idt_entry_t;
typedef struct { uint16_t limit; uint32_t base; } __attribute__((packed)) idtr_t;

extern void *isr_stub_table[];              // 32 exception stubs followed by 16 IRQ stubs
static idt_entry_t idt[48] __attribute__((aligned(16)));
static idtr_t idtr;
static irq_handler_t irq_handlers[16];

void init_idt(void) {
    for (int v = 0; v < 48; v++) {
        uint32_t a = (uint32_t)(uintptr_t)isr_stub_table[v];
        idt[v].lo = a & 0xFFFF; idt[v].sel = 0x08; idt[v].zero = 0; idt[v].attr = 0x8E; idt[v].hi = a >> 16;
    }
    idtr.base = (uint32_t)(uintptr_t)idt;
    idtr.limit = sizeof(idt) - 1;
    __asm__ volatile ("lidt %0" : : "m"(idtr));
}

void irq_install(int irq, irq_handler_t h) {
    irq_handlers[irq] = h;
    pic_unmask(irq);
}

static uint8_t pic_isr(int slave) {
    outb(slave ? 0xA0 : 0x20, 0x0B);        // OCW3: read ISR
    return inb(slave ? 0xA0 : 0x20);
}

void irq_dispatch(int irq) {
    // spurious IRQ 7 / 15: the line is not really in service, so no handler and no EOI to its PIC
    if (irq == 7 && !(pic_isr(0) & 0x80)) return;
    if (irq == 15 && !(pic_isr(1) & 0x80)) { outb(0x20, 0x20); return; }
    if (irq_handlers[irq]) irq_handlers[irq]();
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

static const char *exc_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range", "invalid opcode",
    "device not available", "double fault", "coprocessor overrun", "invalid TSS", "segment not present",
    "stack fault", "general protection fault", "page fault", "reserved", "x87 FPU error",
    "alignment check", "machine check", "SIMD FP error", "virtualization", "?", "?", "?", "?", "?", "?",
    "?", "?", "?", "security", "?"
};

extern void panic_screen(const char *title, const char *detail);

void exception_handler(exc_frame_t *f) {
    irq_disable();
    char detail[160];
    snprintf(detail, sizeof(detail), "eip=%08x err=%x eax=%08x esp=%08x", f->eip, f->err, f->eax, f->esp);
    kprintf("\nFATAL EXCEPTION %u (%s)\n", f->vector, f->vector < 32 ? exc_names[f->vector] : "?");
    kprintf("  eip=%08x cs=%04x eflags=%08x err=%08x\n", f->eip, f->cs, f->eflags, f->err);
    kprintf("  eax=%08x ebx=%08x ecx=%08x edx=%08x\n", f->eax, f->ebx, f->ecx, f->edx);
    kprintf("  esi=%08x edi=%08x ebp=%08x esp=%08x\n", f->esi, f->edi, f->ebp, f->esp);
    if (f->vector == 14) {
        uint32_t cr2; __asm__ volatile ("movl %%cr2, %0" : "=r"(cr2));
        kprintf("  cr2=%08x (faulting address)\n", cr2);
    }
    panic_screen(f->vector < 32 ? exc_names[f->vector] : "exception", detail);
    for (;;) cpu_halt();
}
