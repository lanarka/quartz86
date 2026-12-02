// =============================================================================
// quartz86 - host.h
// -----------------------------------------------------------------------------
// The handful of services the VM core (vm.c / bus.c) needs from "whatever it runs on". The raylib/
// Linux build got these from libc; quartz86 gets them straight from the hardware drivers (host.c).
// =============================================================================
#ifndef HOST_H
#define HOST_H

#include <stdint.h>
#include <stddef.h>

typedef struct { int year, month, day, hour, minute, second, weekday; } host_time_t;

int64_t host_now_ms(void);                   // wall-clock milliseconds since the Unix epoch
int64_t host_epoch_s(void);                  // wall-clock seconds since the Unix epoch
void    host_time(host_time_t *t, int *ms);  // broken-down wall clock (+ millisecond part)
void    host_wait_us(uint64_t us);           // block for (about) this long

// Resolves the program image the VM boots. `name` is whatever vm.create() was given; quartz86 boots
// the first Multiboot module regardless of the name. The returned memory is owned by the host.
int     host_load_image(const char *name, const uint8_t **data, size_t *len);

#endif
