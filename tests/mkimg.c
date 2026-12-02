// PicoTube - tests/mkimg.c - a card image for the real FatFs: mkimg IMG MB KIND [FILE ...]
//   KIND: mbr1 (one FAT32 partition), mbr3 (FAT32 + two FAT16: like a PicoVerse card
//   with Nextor's), floppy (no MBR); the FILEs go to /MOVIES on the first
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
PARTITION VolToPart[FF_VOLUMES] = { { 0, 1 }, { 0, 2 }, { 0, 3 }, { 0, 4 } };

static void put(const char *dst, const char *src)
{
    FILE *s = fopen(src, "rb");
    FIL f;
    if (!s || f_open(&f, dst, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { fprintf(stderr, "cannot put %s\n", src); exit(1); }
    char b[65536];
    size_t n;
    UINT w;
    while ((n = fread(b, 1, sizeof b, s)) > 0) f_write(&f, b, (UINT)n, &w);
    f_close(&f);
    fclose(s);
}

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    setenv("SIM_IMG", argv[1], 1);
    FILE *z = fopen(argv[1], "wb");
    fseeko(z, (off_t)atoi(argv[2]) * 1048576 - 1, SEEK_SET);
    fputc(0, z);
    fclose(z);
    static BYTE work[FF_MAX_SS * 8];
    static FATFS fs[4];
    const char *kind = argv[3];
    int vols = 1;
    if (!strcmp(kind, "floppy"))
    {
        VolToPart[0].pt = 0;
        MKFS_PARM p = { FM_FAT32 | FM_SFD, 0, 0, 0, 0 };
        if (f_mkfs("0:", &p, work, sizeof work)) return 3;
    }
    else
    {
        LBA_t pl[4] = { 0 };
        if (!strcmp(kind, "mbr3")) { pl[0] = 60; pl[1] = 20; pl[2] = 20; vols = 3; } else pl[0] = 100;
        if (f_fdisk(0, pl, work)) return 4;
        for (int v = 0; v < vols; v++)
        {
            char d[3] = { (char)('0' + v), ':', 0 };
            MKFS_PARM p = { v ? FM_FAT : FM_FAT32, 0, 0, 0, 0 };
            if (f_mkfs(d, &p, work, sizeof work)) { fprintf(stderr, "mkfs %d\n", v); return 5; }
        }
    }
    for (int v = 0; v < vols; v++)
    {
        char d[3] = { (char)('0' + v), ':', 0 };
        if (f_mount(&fs[v], d, 1)) return 6;
        if (v) { char lb[16]; snprintf(lb, sizeof lb, "%sNEXTOR%d", d, v); f_setlabel(lb); f_mkdir(v == 1 ? "1:/GAMES" : "2:/DEMOS"); }
    }
    f_setlabel("0:PICOVERSE");
    f_mkdir("0:/MOVIES");
    f_mkdir("0:/ROMS");
    for (int i = 4; i < argc; i++)
    {
        const char *b = strrchr(argv[i], '/');
        char dst[300];
        snprintf(dst, sizeof dst, "0:/MOVIES/%s", b ? b + 1 : argv[i]);
        put(dst, argv[i]);
    }
    for (int v = 0; v < vols; v++) { char d[3] = { (char)('0' + v), ':', 0 }; f_mount(NULL, d, 0); }
    printf("%s: %s, %d volume(s)\n", argv[1], kind, vols);
    return 0;
}
