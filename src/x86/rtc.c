#include <kernel/cpu.h>
#include <kernel/io.h>
#include <stdint.h>

static int64_t boot_epoch_s;          // CMOS clock at boot, converted as if it were UTC
static uint64_t boot_uptime_ms;

static uint8_t cmos(uint8_t reg) { outb(0x70, reg); io_wait(); return inb(0x71); }

// Howard Hinnant's days_from_civil / civil_from_days
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

void rtc_init(void) {
    uint8_t s, mi, h, d, mo, y, c, b;
    uint8_t s2, mi2, h2, d2, mo2, y2;
    int guard = 0;
    do {                                  // read twice until stable and not mid-update
        while ((cmos(0x0A) & 0x80) && guard++ < 100000) ;
        s = cmos(0); mi = cmos(2); h = cmos(4); d = cmos(7); mo = cmos(8); y = cmos(9);
        while ((cmos(0x0A) & 0x80) && guard++ < 100000) ;
        s2 = cmos(0); mi2 = cmos(2); h2 = cmos(4); d2 = cmos(7); mo2 = cmos(8); y2 = cmos(9);
    } while ((s != s2 || mi != mi2 || h != h2 || d != d2 || mo != mo2 || y != y2) && guard++ < 100);
    c = cmos(0x32);
    b = cmos(0x0B);

    int pm = h & 0x80;
    h &= 0x7F;
    #define BCD(x) ((uint8_t)(((x) & 0x0F) + ((x) >> 4) * 10))
    if (!(b & 0x04)) { s = BCD(s); mi = BCD(mi); h = BCD(h); d = BCD(d); mo = BCD(mo); y = BCD(y); c = BCD(c); }
    if (!(b & 0x02) && pm) h = (uint8_t)((h % 12) + 12);   // 12-hour mode with PM bit
    int year = (c >= 19 && c <= 30 ? c * 100 : 2000) + y;
    if (mo < 1 || mo > 12 || d < 1 || d > 31) { year = 2026; mo = 1; d = 1; h = mi = s = 0; }

    boot_epoch_s = days_from_civil(year, mo, d) * 86400 + h * 3600 + mi * 60 + s;
    boot_uptime_ms = timer_ms();
}

int64_t rtc_epoch_ms(void) {
    return boot_epoch_s * 1000 + (int64_t)(timer_ms() - boot_uptime_ms);
}

void rtc_now(civil_t *c, int *ms) {
    int64_t t = rtc_epoch_ms();
    int64_t secs = t / 1000; if (t % 1000 < 0) secs--;
    *ms = (int)(t - secs * 1000);
    int64_t days = secs / 86400; int64_t rem = secs - days * 86400;
    if (rem < 0) { rem += 86400; days--; }
    civil_from_days(days, &c->year, &c->month, &c->day);
    c->hour = (int)(rem / 3600); c->minute = (int)(rem % 3600 / 60); c->second = (int)(rem % 60);
    int64_t wd = (days + 4) % 7; if (wd < 0) wd += 7;     // 1970-01-01 was a Thursday
    c->weekday = (int)wd;
}

// ---- reset / power off ------------------------------------------------------------------------
__attribute__((noreturn)) void machine_reboot(void) {
    irq_disable();
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;
    outb(0x64, 0xFE);                    // pulse the CPU reset line via the 8042
    for (;;) cpu_halt();
}

__attribute__((noreturn)) void machine_poweroff(void) {
    irq_disable();
    outw(0x604, 0x2000);                 // QEMU (ACPI PM1a)
    outw(0xB004, 0x2000);                // old Bochs/QEMU
    outw(0x4004, 0x3400);                // VirtualBox
    for (;;) cpu_halt();
}
