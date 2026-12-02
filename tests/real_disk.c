// PicoTube - tests/real_disk.c - the real FatFs (pico/lib/.../ff15) on a disk image
// ($SIM_IMG), for the simulator and mkimg: the card's MBR, partitions, file systems
// as the cartridge sees them
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"

static FILE *img;
static FILE *open_img(void)
{
    if (!img) img = fopen(getenv("SIM_IMG") ? getenv("SIM_IMG") : "card.img", "r+b");
    return img;
}
DSTATUS disk_initialize(BYTE pdrv) { return pdrv == 0 && open_img() ? 0 : STA_NOINIT; }
DSTATUS disk_status(BYTE pdrv) { return pdrv == 0 && open_img() ? 0 : STA_NOINIT; }
DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || !open_img()) return RES_NOTRDY;
    if (fseeko(img, (off_t)sector * 512, SEEK_SET)) return RES_ERROR;
    size_t n = fread(buff, 512, count, img);
    if (n != count) memset(buff + n * 512, 0, (count - n) * 512);     // (past the end: zeros)
    return RES_OK;
}
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || !open_img()) return RES_NOTRDY;
    if (fseeko(img, (off_t)sector * 512, SEEK_SET)) return RES_ERROR;
    return fwrite(buff, 512, count, img) == count ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv || !open_img()) return RES_NOTRDY;
    switch (cmd)
    {
    case CTRL_SYNC: fflush(img); return RES_OK;
    case GET_SECTOR_COUNT: fseeko(img, 0, SEEK_END); *(LBA_t *)buff = (LBA_t)(ftello(img) / 512); return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buff = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
    default: return RES_PARERR;
    }
}
DWORD get_fattime(void) { return ((DWORD)(2026 - 1980) << 25) | (12u << 21) | (2u << 16); }
