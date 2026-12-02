// Minimal ATA PIO driver (LBA28 + LBA48), polling only. Backs Quartz's BUS_DEV_DISK0/DISK1.
#include <kernel/ata.h>
#include <kernel/cpu.h>
#include <kernel/io.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint16_t io, ctl;
    int slave, present, lba48;
    uint64_t sectors;
} ata_dev_t;

static ata_dev_t dev[4] = {
    { .io = 0x1F0, .ctl = 0x3F6, .slave = 0 }, { .io = 0x1F0, .ctl = 0x3F6, .slave = 1 },
    { .io = 0x170, .ctl = 0x376, .slave = 0 }, { .io = 0x170, .ctl = 0x376, .slave = 1 },
};
static const char *names[4] = { "primary master", "primary slave", "secondary master", "secondary slave" };

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

static void delay400(ata_dev_t *d) { for (int i = 0; i < 4; i++) inb(d->ctl); }

static void select_dev(ata_dev_t *d, uint8_t extra) {
    outb(d->io + 6, (uint8_t)(0xA0 | (d->slave << 4) | extra));
    delay400(d);
}

static int wait_not_busy(ata_dev_t *d, uint32_t timeout_ms) {
    uint64_t end = timer_ms() + timeout_ms;
    for (;;) {
        uint8_t s = inb(d->ctl);
        if (!(s & ST_BSY)) return 1;
        if (timer_ms() > end) return 0;
    }
}
// waits for BSY=0 then DRQ=1; returns 0 on ERR/DF/timeout
static int wait_drq(ata_dev_t *d, uint32_t timeout_ms) {
    uint64_t end = timer_ms() + timeout_ms;
    for (;;) {
        uint8_t s = inb(d->ctl);
        if (!(s & ST_BSY)) {
            if (s & (ST_ERR | ST_DF)) return 0;
            if (s & ST_DRQ) return 1;
        }
        if (timer_ms() > end) return 0;
    }
}

static void probe(int i) {
    ata_dev_t *d = &dev[i];
    d->present = 0;
    outb(d->ctl, 0x02);                              // nIEN: we poll, never take IRQ14/15
    select_dev(d, 0);
    outb(d->io + 2, 0); outb(d->io + 3, 0); outb(d->io + 4, 0); outb(d->io + 5, 0);
    outb(d->io + 7, 0xEC);                           // IDENTIFY
    delay400(d);
    uint8_t s = inb(d->io + 7);
    if (s == 0 || s == 0xFF) return;                 // nothing there / floating bus
    if (!wait_not_busy(d, 500)) return;
    if (inb(d->io + 4) || inb(d->io + 5)) return;    // ATAPI or SATA signature: not a plain ATA disk
    if (!wait_drq(d, 500)) return;

    uint16_t id[256];
    insw(d->io, id, 256);
    if (!(id[49] & (1 << 9))) return;                // no LBA support
    d->lba48 = (id[83] & (1 << 10)) != 0;
    d->sectors = d->lba48
        ? ((uint64_t)id[103] << 48) | ((uint64_t)id[102] << 32) | ((uint64_t)id[101] << 16) | id[100]
        : ((uint32_t)id[61] << 16) | id[60];
    if (d->sectors == 0) return;
    d->present = 1;
}

void ata_init(void) {
    for (int i = 0; i < 4; i++) {
        probe(i);
        if (dev[i].present)
            kprintf("ata: %s: %u sectors (%u MiB)%s\n", names[i], (uint32_t)dev[i].sectors,
                    (uint32_t)(dev[i].sectors >> 11), dev[i].lba48 ? " LBA48" : "");
    }
}

int ata_present(int i) { return i >= 0 && i < 4 && dev[i].present; }
uint64_t ata_sectors(int i) { return ata_present(i) ? dev[i].sectors : 0; }
const char *ata_name(int i) { return (i >= 0 && i < 4) ? names[i] : "?"; }

static void setup_cmd(ata_dev_t *d, uint64_t lba, uint32_t count, int use48, uint8_t cmd28, uint8_t cmd48) {
    wait_not_busy(d, 1000);
    if (use48) {
        select_dev(d, 0x40);
        outb(d->io + 2, (uint8_t)(count >> 8));
        outb(d->io + 3, (uint8_t)(lba >> 24));
        outb(d->io + 4, (uint8_t)(lba >> 32));
        outb(d->io + 5, (uint8_t)(lba >> 40));
        outb(d->io + 2, (uint8_t)count);
        outb(d->io + 3, (uint8_t)lba);
        outb(d->io + 4, (uint8_t)(lba >> 8));
        outb(d->io + 5, (uint8_t)(lba >> 16));
        outb(d->io + 7, cmd48);
    } else {
        select_dev(d, (uint8_t)(0x40 | ((lba >> 24) & 0x0F)));
        outb(d->io + 2, (uint8_t)count);             // 0 means 256
        outb(d->io + 3, (uint8_t)lba);
        outb(d->io + 4, (uint8_t)(lba >> 8));
        outb(d->io + 5, (uint8_t)(lba >> 16));
        outb(d->io + 7, cmd28);
    }
    delay400(d);
}

int ata_read(int i, uint64_t lba, uint32_t count, void *buf) {
    if (!ata_present(i) || lba + count > dev[i].sectors) return -1;
    ata_dev_t *d = &dev[i];
    uint8_t *p = buf;
    while (count) {
        uint32_t n = count > 128 ? 128 : count;
        int use48 = d->lba48 && (lba + n > 0x0FFFFFFF || lba > 0x0FFFFFFF);
        setup_cmd(d, lba, n, use48, 0x20, 0x24);
        for (uint32_t s = 0; s < n; s++) {
            if (!wait_drq(d, 2000)) return -1;
            insw(d->io, p, 256);
            p += 512;
        }
        lba += n; count -= n;
    }
    return 0;
}

int ata_write(int i, uint64_t lba, uint32_t count, const void *buf) {
    if (!ata_present(i) || lba + count > dev[i].sectors) return -1;
    ata_dev_t *d = &dev[i];
    const uint8_t *p = buf;
    int use48_any = d->lba48 && (lba + count > 0x0FFFFFFF);
    while (count) {
        uint32_t n = count > 128 ? 128 : count;
        int use48 = use48_any || (d->lba48 && lba > 0x0FFFFFFF);
        setup_cmd(d, lba, n, use48, 0x30, 0x34);
        for (uint32_t s = 0; s < n; s++) {
            if (!wait_drq(d, 2000)) return -1;
            outsw(d->io, p, 256);
            p += 512;
        }
        if (!wait_not_busy(d, 2000)) return -1;
        lba += n; count -= n;
    }
    // flush the drive's write cache so the data really is on the medium
    wait_not_busy(d, 1000);
    select_dev(d, 0);
    outb(d->io + 7, d->lba48 ? 0xEA : 0xE7);
    delay400(d);
    wait_not_busy(d, 5000);
    return 0;
}
