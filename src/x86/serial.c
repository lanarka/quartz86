// COM1, 115200 8N1. This is where printf()/kprintf() and OP_DEBUG output end up
// (QEMU: -serial stdio).
#include <kernel/cpu.h>
#include <kernel/io.h>
#include <stdio.h>

#define COM1 0x3F8
static int serial_ok;

void init_serial(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);               // divisor 1 = 115200 baud
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x1E);               // loopback self-test
    outb(COM1 + 0, 0xAE);
    if (inb(COM1 + 0) != 0xAE) { serial_ok = 0; return; }
    outb(COM1 + 4, 0x0F);
    serial_ok = 1;
}

void serial_putc(char c) {
    if (!serial_ok) return;
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) ;
    outb(COM1, (uint8_t)c);
}

int serial_getc_nonblock(void) {
    if (!serial_ok || !(inb(COM1 + 5) & 1)) return -1;
    return inb(COM1);
}

// ---- kernel log -------------------------------------------------------------------------------
#define KLOG_LINE 120
static char klog_cur[KLOG_LINE];
static char klog_prev[KLOG_LINE];
static int  klog_n;

void klog_putc(char c) {
    if (c == '\n') {
        klog_cur[klog_n] = 0;
        if (klog_n) { for (int i = 0; i <= klog_n; i++) klog_prev[i] = klog_cur[i]; }
        klog_n = 0;
    } else if (c != '\r' && klog_n < KLOG_LINE - 1) {
        klog_cur[klog_n++] = c;
    }
}
const char *klog_last_line(void) { return klog_prev; }

int putchar(int c) {
    if (c == '\n') serial_putc('\r');
    serial_putc((char)c);
    klog_putc((char)c);
    return c;
}
