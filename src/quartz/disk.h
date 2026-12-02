// =============================================================================
// quartz86 - disk.h
// -----------------------------------------------------------------------------
// Raw, sector-addressed virtual disk, same contract as the raylib/Linux build: no filesystem, a
// flat run of 512-byte sectors, the program builds whatever it likes on top.
//
// On bare metal the "image file" is one of:
//   ATA  a real/emulated IDE disk (primary/secondary x master/slave), driven by PIO
//   MOD  a GRUB module loaded into RAM (volatile: writes live until power-off)
// =============================================================================

#ifndef DISK_H
#define DISK_H

#include <stdint.h>

#define DISK_SECTOR_SIZE 512u

typedef struct {
    int       kind;            // 0 = closed, 1 = ATA, 2 = RAM module
    int       ata_dev;         // 0..3, see kernel/ata.h
    uint8_t  *ram;             // RAM module backing store
    uint64_t  sector_count;
} DiskDrive;

// `spec`: "pm" | "ps" | "sm" | "ss" (ATA position) or "mod<N>" (Multiboot module N as RAM disk).
// Returns 1 on success, 0 on failure.
int disk_open(DiskDrive *drive, const char *spec);
void disk_close(DiskDrive *drive);

// Same semantics as before: `len` need not be a sector multiple, must not run past the end.
// Return bytes transferred (== len) or -1.
int64_t disk_read(DiskDrive *drive, uint64_t lba, uint8_t *buf, uint32_t len);
int64_t disk_write(DiskDrive *drive, uint64_t lba, const uint8_t *buf, uint32_t len);

#endif
