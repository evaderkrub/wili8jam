// src/fw2/ramdisk.h — configure the FatFS PSRAM ramdisk backing store (pdrv 0).
#ifndef FW2_RAMDISK_H
#define FW2_RAMDISK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Point the ramdisk (FatFS volume "0:") at `sectors` 512-byte sectors at `base`.
void fw2_ramdisk_init(void *base, uint32_t sectors);
#ifdef __cplusplus
}
#endif
#endif
