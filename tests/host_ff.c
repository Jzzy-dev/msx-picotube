#include <time.h>
// PicoTube - tests/host_ff.c - FatFs on the PC's files (see hostinc/ff.h)
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define DIR FF_DIR                      // (FatFs's DIR, not the C library's)
#include "ff.h"
#undef DIR
#include <dirent.h>

static void host_path(char *o, size_t n, const char *p)
{
    const char *root = getenv("SIM_SD") ? getenv("SIM_SD") : "sd";
    if (p[0] >= '1' && p[0] <= '3' && p[1] == ':')
    {
        // (the card's other partitions: $SIM_SD_1 ...)
        char k[12] = "SIM_SD_";
        k[7] = p[0];
        root = getenv(k) ? getenv(k) : "/nonexistent";
        p += 2;
    }
    if (!strncmp(p, "0:", 2)) p += 2;
    snprintf(o, n, "%s%s%s", root, *p == '/' ? "" : "/", p);
}

FRESULT f_mount(FATFS *fs, const char *path, BYTE opt)
{
    (void)fs; (void)opt;
    if (path && path[0] >= '1' && path[0] <= '3' && path[1] == ':') { char k[12] = "SIM_SD_"; k[7] = path[0]; return getenv(k) ? FR_OK : FR_NOT_READY; }
    return FR_OK;
}
FRESULT f_getlabel(const char *path, char *label, DWORD *vsn)
{
    (void)path; if (vsn) *vsn = 0;
    snprintf(label, 12, "%s", path && path[0] == '1' ? "GAMES" : "");
    return FR_OK;
}
FRESULT f_open(FIL *fp, const char *path, BYTE mode)
{
    (void)mode;
    char h[600];
    host_path(h, sizeof h, path);
    if (mode & FA_WRITE)
    {
        fp->fp = fopen(h, (mode & FA_CREATE_ALWAYS) ? "w+b" : "r+b");
        if (!fp->fp && (mode & (FA_OPEN_ALWAYS | FA_CREATE_ALWAYS))) fp->fp = fopen(h, "w+b");
    }
    else fp->fp = fopen(h, "rb");
    return fp->fp ? FR_OK : FR_NO_FILE;
}
FRESULT f_read(FIL *fp, void *b, UINT n, UINT *br) { *br = (UINT)fread(b, 1, n, fp->fp); return FR_OK; }
FRESULT f_lseek(FIL *fp, FSIZE_t o) { return fseek(fp->fp, (long)o, SEEK_SET) ? FR_DISK_ERR : FR_OK; }
FRESULT f_close(FIL *fp) { if (fp->fp) fclose(fp->fp); fp->fp = NULL; return FR_OK; }
FSIZE_t f_tell(FIL *fp) { return (FSIZE_t)ftell(fp->fp); }
FRESULT f_opendir(FF_DIR *dp, const char *path)
{
    host_path(dp->path, sizeof dp->path, path);
    dp->d = opendir(dp->path);
    return dp->d ? FR_OK : FR_NO_PATH;
}
FRESULT f_readdir(FF_DIR *dp, FILINFO *fi)
{
    struct dirent *e;
    do { e = readdir((DIR *)dp->d); } while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
    if (!e) { fi->fname[0] = 0; return FR_OK; }
    snprintf(fi->fname, sizeof fi->fname, "%s", e->d_name);
    char full[900];
    snprintf(full, sizeof full, "%s/%s", dp->path, e->d_name);
    struct stat st;
    fi->fattrib = (!stat(full, &st) && S_ISDIR(st.st_mode)) ? AM_DIR : 0;
    fi->fsize = (FSIZE_t)st.st_size;
    { struct tm *tm = localtime(&st.st_mtime); fi->fdate = tm ? (uint16_t)((tm->tm_year - 80) << 9 | (tm->tm_mon + 1) << 5 | tm->tm_mday) : 0; fi->ftime = 0; }
    return FR_OK;
}
FRESULT f_closedir(FF_DIR *dp) { if (dp->d) closedir((DIR *)dp->d); dp->d = NULL; return FR_OK; }

#include <unistd.h>
FRESULT f_write(FIL *fp, const void *b, UINT n, UINT *bw) { *bw = (UINT)fwrite(b, 1, n, fp->fp); return *bw == n ? FR_OK : FR_DISK_ERR; }
FRESULT f_truncate(FIL *fp) { fflush(fp->fp); return ftruncate(fileno(fp->fp), ftell(fp->fp)) ? FR_DISK_ERR : FR_OK; }
FSIZE_t f_size(FIL *fp) { long at = ftell(fp->fp); fseek(fp->fp, 0, SEEK_END); long n = ftell(fp->fp); fseek(fp->fp, at, SEEK_SET); return (FSIZE_t)n; }
FRESULT f_mkdir(const char *path) { char h[600]; host_path(h, sizeof h, path); return mkdir(h, 0777) ? FR_EXIST : FR_OK; }
FRESULT f_stat(const char *path, FILINFO *fi)
{
    char h[600]; struct stat st;
    host_path(h, sizeof h, path);
    if (stat(h, &st)) return FR_NO_FILE;
    fi->fsize = (FSIZE_t)st.st_size;
    { struct tm *tm = localtime(&st.st_mtime); fi->fdate = tm ? (uint16_t)((tm->tm_year - 80) << 9 | (tm->tm_mon + 1) << 5 | tm->tm_mday) : 0; fi->ftime = 0; }
    fi->fattrib = S_ISDIR(st.st_mode) ? AM_DIR : 0;
    return FR_OK;
}
FRESULT f_unlink(const char *path) { char h[600]; host_path(h, sizeof h, path); return remove(h) ? FR_NO_FILE : FR_OK; }
FRESULT f_rename(const char *a, const char *b) { char x[600], y[600]; host_path(x, sizeof x, a); host_path(y, sizeof y, b); return rename(x, y) ? FR_DENIED : FR_OK; }
