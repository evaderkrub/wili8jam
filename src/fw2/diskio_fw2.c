// src/fw2/diskio_fw2.c — FatFS diskio for FreeWili 2.
//   pdrv 0 = PSRAM ramdisk (holds the baked-in ROM carts; writable but volatile)
//   pdrv 1 = USB mass-storage (wired up in Phase 4; reports no-disk until then)
#include "ff.h"
#include "diskio.h"
#include "usb/usb_msc.h"
#include <string.h>

#define SS 512u

static uint8_t *rd_base = 0;     // ramdisk backing store (in PSRAM)
static LBA_t    rd_sectors = 0;

// Configure the ramdisk backing store. Call before f_mkfs/f_mount of "0:".
void fw2_ramdisk_init(void *base, uint32_t sectors) {
    rd_base = (uint8_t *)base;
    rd_sectors = sectors;
}

DSTATUS disk_status(BYTE pdrv) {
    if (pdrv == 0) return rd_base ? 0 : STA_NODISK;
    if (pdrv == 1) return usb_msc_ready() ? 0 : STA_NODISK;
    return STA_NODISK;
}

DSTATUS disk_initialize(BYTE pdrv) {
    return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv == 0) {
        if (!rd_base) return RES_NOTRDY;
        if (sector + count > rd_sectors) return RES_PARERR;
        memcpy(buff, rd_base + (size_t)sector * SS, (size_t)count * SS);
        return RES_OK;
    }
    if (pdrv == 1) {
        if (!usb_msc_ready()) return RES_NOTRDY;
        return usb_msc_read((uint32_t)sector, count, buff) == MSC_OK ? RES_OK : RES_ERROR;
    }
    return RES_NOTRDY;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv == 0) {
        if (!rd_base) return RES_NOTRDY;
        if (sector + count > rd_sectors) return RES_PARERR;
        memcpy(rd_base + (size_t)sector * SS, buff, (size_t)count * SS);
        return RES_OK;
    }
    if (pdrv == 1) {
        if (!usb_msc_ready()) return RES_NOTRDY;
        return usb_msc_write((uint32_t)sector, count, buff) == MSC_OK ? RES_OK : RES_ERROR;
    }
    return RES_NOTRDY;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    if (pdrv == 0) {
        if (!rd_base) return RES_NOTRDY;
        switch (cmd) {
            case CTRL_SYNC:        return RES_OK;
            case GET_SECTOR_COUNT: *(LBA_t *)buff = rd_sectors; return RES_OK;
            case GET_SECTOR_SIZE:  *(WORD  *)buff = (WORD)SS;   return RES_OK;
            case GET_BLOCK_SIZE:   *(DWORD *)buff = 1;          return RES_OK;
            default:               return RES_PARERR;
        }
    }
    if (pdrv == 1) {
        if (!usb_msc_ready()) return RES_NOTRDY;
        switch (cmd) {
            case CTRL_SYNC:        return RES_OK;
            case GET_SECTOR_COUNT: *(LBA_t *)buff = usb_msc_block_count(); return RES_OK;
            case GET_SECTOR_SIZE:  *(WORD  *)buff = (WORD)usb_msc_block_size(); return RES_OK;
            case GET_BLOCK_SIZE:   *(DWORD *)buff = 1; return RES_OK;
            default:               return RES_PARERR;
        }
    }
    return RES_NOTRDY;
}
