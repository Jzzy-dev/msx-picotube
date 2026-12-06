// PicoTube - tests/hostinc/ff.h - the bits of FatFs the cartridge's movie
// player uses, on the PC's files (tests/host_ff.c): "0:/..." is $SIM_SD/...
#pragma once
#include <stdio.h>
#include <stdint.h>
typedef unsigned int UINT;
typedef uint8_t BYTE;
typedef uint32_t FSIZE_t;
typedef uint32_t DWORD;
typedef enum { FR_OK = 0, FR_DISK_ERR, FR_NO_FILE = 4, FR_NO_PATH = 5, FR_DENIED = 7, FR_EXIST = 8, FR_NOT_READY = 3 } FRESULT;
typedef struct { int dummy; } FATFS;
typedef struct { FILE *fp; } FIL;
typedef struct { void *d; char path[512]; } DIR;
typedef struct { char fname[256]; BYTE fattrib; FSIZE_t fsize; uint16_t fdate, ftime; } FILINFO;
#define FA_READ 0x01
#define FA_WRITE 0x02
#define FA_OPEN_ALWAYS 0x10
#define FA_CREATE_ALWAYS 0x08
#define AM_DIR  0x10
#define AM_HID  0x02
#define AM_SYS  0x04
FRESULT f_getlabel(const char *path, char *label, DWORD *vsn);
FRESULT f_mount(FATFS *fs, const char *path, BYTE opt);
FRESULT f_open(FIL *fp, const char *path, BYTE mode);
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br);
FRESULT f_lseek(FIL *fp, FSIZE_t ofs);
FRESULT f_close(FIL *fp);
FSIZE_t f_tell(FIL *fp);
FRESULT f_opendir(DIR *dp, const char *path);
FRESULT f_readdir(DIR *dp, FILINFO *fno);
FRESULT f_closedir(DIR *dp);
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw);
FRESULT f_truncate(FIL *fp);
FSIZE_t f_size(FIL *fp);
FRESULT f_mkdir(const char *path);
FRESULT f_stat(const char *path, FILINFO *fno);
FRESULT f_unlink(const char *path);
FRESULT f_rename(const char *from, const char *to);
