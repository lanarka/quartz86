// PIT channel 0 @ 1000 Hz drives the millisecond clock. Microsecond precision (OP_WAIT) comes from
// the TSC, calibrated once against the PIT after interrupts are on.
#include <kernel/cpu.h>
#include <kernel/io.h>
#include <stdint.h>

static volatile uint32_t ms_lo, ms_hi;
static uint32_t tsc_per_us;            // 0 until calibrated
static uint64_t tsc_base;              // tsc at calibration
static uint64_t us_base;               // microseconds (from ms) at calibration

static void timer_irq(void) {
    if (++ms_lo == 0) ms_hi++;
    pcspk_tick(timer_ms());
}

void init_timer(void) {
    uint32_t div = 1193182 / TIMER_HZ;
    outb(0x43, 0x34);                   // channel 0, lobyte/hibyte, mode 2 (rate generator)
    outb(0x40, div & 0xFF);
    outb(0x40, (div >> 8) & 0xFF);
    irq_install(0, timer_irq);
}

uint64_t timer_ms(void) {
    uint32_t hi, lo;
    do { hi = ms_hi; lo = ms_lo; } while (hi != ms_hi);
    return ((uint64_t)hi << 32) | lo;
}

void timer_calibrate(void) {
    // wait for a tick edge, then measure 50 ms of TSC
    uint32_t t = ms_lo;
    while (ms_lo == t) ;
    uint64_t a = rdtsc(); uint32_t t0 = ms_lo;
    while ((uint32_t)(ms_lo - t0) < 50) ;
    uint64_t b = rdtsc(); uint32_t t1 = ms_lo;
    uint64_t dt_us = (uint64_t)(t1 - t0) * 1000;
    uint64_t per = (b - a) / dt_us;
    if (per >= 50 && per <= 20000) {     // 50 MHz .. 20 GHz: believable
        tsc_per_us = (uint32_t)per;
        tsc_base = b;
        us_base = (uint64_t)t1 * 1000;
    }
}

uint64_t timer_us(void) {
    if (!tsc_per_us) return timer_ms() * 1000;
    return us_base + (rdtsc() - tsc_base) / tsc_per_us;
}

void timer_wait_until_us(uint64_t t) {
    for (;;) {
        uint64_t now = timer_us();
        if (now >= t) return;
        if (t - now > 250) cpu_halt();    // sleep until the next 1 ms tick; only spin the last ~0.25 ms
        // else spin for the tail
    }
}

void delay_us(uint32_t us) { timer_wait_until_us(timer_us() + us); }

// ---- PC speaker (PIT channel 2) --------------------------------------------------------------
static uint64_t beep_end_ms;

void pcspk_beep(uint32_t hz, uint32_t ms) {
    if (hz < 20) hz = 20;
    uint32_t div = 1193182 / hz;
    outb(0x43, 0xB6);
    outb(0x42, div & 0xFF);
    outb(0x42, (div >> 8) & 0xFF);
    outb(0x61, inb(0x61) | 3);
    beep_end_ms = timer_ms() + ms;
}

void pcspk_tick(uint64_t now) {
    if (beep_end_ms && now >= beep_end_ms) {
        outb(0x61, inb(0x61) & 0xFC);
        beep_end_ms = 0;
    }
}
