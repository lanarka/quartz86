#include "host.h"
#include <kernel/boot.h>
#include <kernel/cpu.h>
#include <stdio.h>

int64_t host_now_ms(void) { return rtc_epoch_ms(); }
int64_t host_epoch_s(void) { return rtc_epoch_ms() / 1000; }

void host_time(host_time_t *t, int *ms) {
    civil_t c;
    rtc_now(&c, ms);
    t->year = c.year; t->month = c.month; t->day = c.day;
    t->hour = c.hour; t->minute = c.minute; t->second = c.second; t->weekday = c.weekday;
}

void host_wait_us(uint64_t us) { delay_us((uint32_t)us); }

int host_load_image(const char *name, const uint8_t **data, size_t *len) {
    (void)name;
    if (boot_info.module_count < 1) {
        printf("Error: no program image. Add a Multiboot module, e.g. in grub.cfg:\n"
               "           module /boot/program.bin program\n");
        return 0;
    }
    *data = (const uint8_t *)(uintptr_t)boot_info.modules[0].start;
    *len = boot_info.modules[0].end - boot_info.modules[0].start;
    return 1;
}
