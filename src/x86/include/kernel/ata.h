#ifndef KERNEL_ATA_H
#define KERNEL_ATA_H
#include <stdint.h>

// Four classic IDE positions: 0 = primary master, 1 = primary slave, 2 = secondary master, 3 = secondary slave
void     ata_init(void);                         // IDENTIFY all four (interrupts off, PIO polling only)
int      ata_present(int dev);
uint64_t ata_sectors(int dev);
int      ata_read(int dev, uint64_t lba, uint32_t count, void *buf);         // 0 = ok
int      ata_write(int dev, uint64_t lba, uint32_t count, const void *buf);  // 0 = ok
const char *ata_name(int dev);
#endif
