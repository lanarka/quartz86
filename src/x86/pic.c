#include <kernel/cpu.h>
#include <kernel/io.h>

void init_pic(void) {
    outb(0x20, 0x11); io_wait();            // ICW1: init + ICW4 needed
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();            // ICW2: IRQ0-7  -> vectors 0x20-0x27
    outb(0xA1, 0x28); io_wait();            //       IRQ8-15 -> vectors 0x28-0x2F
    outb(0x21, 0x04); io_wait();            // ICW3: slave on IRQ2
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();            // ICW4: 8086 mode
    outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xFB);                       // everything masked except the cascade line
    outb(0xA1, 0xFF);
}

void pic_unmask(int irq) {
    uint16_t port = irq < 8 ? 0x21 : 0xA1;
    if (irq >= 8) irq -= 8;
    outb(port, inb(port) & (uint8_t)~(1 << irq));
}
void pic_mask(int irq) {
    uint16_t port = irq < 8 ? 0x21 : 0xA1;
    if (irq >= 8) irq -= 8;
    outb(port, inb(port) | (uint8_t)(1 << irq));
}
