#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <kernel/ata.h>
#include <kernel/boot.h>
#include "disk.h"

int disk_open(DiskDrive *d, const char *spec) {
    memset(d, 0, sizeof(*d));
    if (!spec || !spec[0]) return 0;

    static const char *const ata_specs[4] = { "pm", "ps", "sm", "ss" };
    for (int i = 0; i < 4; i++) {
        if (strcmp(spec, ata_specs[i]) == 0) {
            if (!ata_present(i)) return 0;
            d->kind = 1; d->ata_dev = i; d->sector_count = ata_sectors(i);
            return 1;
        }
    }
    if (strncmp(spec, "mod", 3) == 0 && spec[3] >= '0' && spec[3] <= '9') {
        int n = atoi(spec + 3);
        if (n < 0 || n >= boot_info.module_count) return 0;
        uint32_t len = boot_info.modules[n].end - boot_info.modules[n].start;
        if (len < DISK_SECTOR_SIZE || len % DISK_SECTOR_SIZE) {
            printf("VM: module %d is %u bytes, not a whole number of sectors\n", n, len);
            return 0;
        }
        d->kind = 2; d->ram = (uint8_t *)(uintptr_t)boot_info.modules[n].start;
        d->sector_count = len / DISK_SECTOR_SIZE;
        return 1;
    }
    return 0;
}

void disk_close(DiskDrive *d) { memset(d, 0, sizeof(*d)); }

static int bounds_ok(const DiskDrive *d, uint64_t lba, uint32_t len) {
    if (!d->kind) return 0;
    if (len == 0) return 1;
    uint64_t start = lba * DISK_SECTOR_SIZE, total = d->sector_count * DISK_SECTOR_SIZE;
    return start < total && start + len <= total;
}

int64_t disk_read(DiskDrive *d, uint64_t lba, uint8_t *buf, uint32_t len) {
    if (!bounds_ok(d, lba, len)) return -1;
    if (len == 0) return 0;
    if (d->kind == 2) { memcpy(buf, d->ram + lba * DISK_SECTOR_SIZE, len); return len; }

    uint32_t full = len / DISK_SECTOR_SIZE, tail = len % DISK_SECTOR_SIZE;
    if (full && ata_read(d->ata_dev, lba, full, buf) != 0) return -1;
    if (tail) {
        uint8_t sec[DISK_SECTOR_SIZE];
        if (ata_read(d->ata_dev, lba + full, 1, sec) != 0) return -1;
        memcpy(buf + (size_t)full * DISK_SECTOR_SIZE, sec, tail);
    }
    return len;
}

int64_t disk_write(DiskDrive *d, uint64_t lba, const uint8_t *buf, uint32_t len) {
    if (!bounds_ok(d, lba, len)) return -1;
    if (len == 0) return 0;
    if (d->kind == 2) { memcpy(d->ram + lba * DISK_SECTOR_SIZE, buf, len); return len; }

    uint32_t full = len / DISK_SECTOR_SIZE, tail = len % DISK_SECTOR_SIZE;
    if (full && ata_write(d->ata_dev, lba, full, buf) != 0) return -1;
    if (tail) {                                   // partial last sector: read-modify-write
        uint8_t sec[DISK_SECTOR_SIZE];
        if (ata_read(d->ata_dev, lba + full, 1, sec) != 0) return -1;
        memcpy(sec, buf + (size_t)full * DISK_SECTOR_SIZE, tail);
        if (ata_write(d->ata_dev, lba + full, 1, sec) != 0) return -1;
    }
    return len;
}
