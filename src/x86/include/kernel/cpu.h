#ifndef KERNEL_CPU_H
#define KERNEL_CPU_H
#include <stdint.h>

// ---- GDT (flat 4 GiB code/data) --------------------------------------------------------------
void init_gdt(void);

// ---- IDT / interrupts ------------------------------------------------------------------------
typedef struct {
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;   // pusha
    uint32_t vector, err;
    uint32_t eip, cs, eflags;
} exc_frame_t;

typedef void (*irq_handler_t)(void);
void init_idt(void);
void irq_install(int irq, irq_handler_t handler);       // also unmasks the line
void irq_dispatch(int irq);                             // called from the assembly stubs
void exception_handler(exc_frame_t *f);

// ---- 8259 PIC --------------------------------------------------------------------------------
void init_pic(void);
void pic_mask(int irq);
void pic_unmask(int irq);

// ---- PIT / time ------------------------------------------------------------------------------
#define TIMER_HZ 1000
void     init_timer(void);                  // PIT @ TIMER_HZ, enables IRQ0
uint64_t timer_ms(void);                    // milliseconds since boot
uint64_t timer_us(void);                    // microseconds since boot (TSC-based once calibrated)
void     timer_calibrate(void);             // call with interrupts enabled
void     delay_us(uint32_t us);             // busy-wait, sleeps in `hlt` while it can
void     timer_wait_until_us(uint64_t t);   // sleep (hlt) until timer_us() >= t

// ---- PC speaker ------------------------------------------------------------------------------
void pcspk_beep(uint32_t hz, uint32_t ms);  // non-blocking
void pcspk_tick(uint64_t now_ms);           // called from the timer IRQ

// ---- RTC (CMOS) ------------------------------------------------------------------------------
typedef struct { int year, month, day, hour, minute, second, weekday; } civil_t;
void     rtc_init(void);                    // reads the CMOS clock once
void     rtc_now(civil_t *c, int *ms);      // wall clock = CMOS-at-boot + uptime
int64_t  rtc_epoch_ms(void);                // same, as "Unix" ms (CMOS time taken as UTC)

// ---- Serial (COM1) ---------------------------------------------------------------------------
void init_serial(void);
void serial_putc(char c);
int  serial_getc_nonblock(void);            // -1 if nothing waiting

// ---- Kernel log (ring buffer, last lines are shown on the screen when the VM dies) -----------
void klog_putc(char c);
const char *klog_last_line(void);

// ---- Reboot / power ---------------------------------------------------------------------------
__attribute__((noreturn)) void machine_reboot(void);
__attribute__((noreturn)) void machine_poweroff(void);
#endif
