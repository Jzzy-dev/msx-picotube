#define _GNU_SOURCE
#include <time.h>
// PicoTube - tests/sim.c - the MSX ROM on a simulated MSX2, with the real
// cartridge code (pico/app.c and the rest) and a simulated ESP-01 that
// connects it to a pretend PicoAmp for Windows running the real encoder
// (vstream.c) on a moving test picture, or on the frames of a raw RGB file.
//
//   (the command: README.md, Simulator)
//   ./sim msx/PICOTUBE.ROM out [frames.rgb, 128 x 72]
//
// Z80 (superzazu/z80) at 3.58 MHz with one extra T-state per instruction
// (the MSX's M1 wait), PAL frame interrupts calling H.TIMI, BIOS calls
// handled here, a V9938 model (ports 98h-9Bh, 128 KB VRAM, palette, HMMV).
// Core 1 runs every simulated millisecond. The cartridge answers without
// wait states (on the real one OUTI from it is ~5% slower).
// The script: the PC's address, W, the second entry, keys, ESC, test video.
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "z80.h"
#include "proto.h"
#include "app.h"
#include "pclink.h"
#include "vstream.h"
#include "fake_esp.h"
#include "net/link.h"
#include "pcview.h"
#include "movie.h"
#include "pcview.h"
#include "movie.h"

#define CPU_HZ   3579545u
#define FRAME_T  71364u

static uint8_t ram[65536];
static int page2_cart;
static z80 cpu;
static void check_copy(void);
static unsigned long next_int;
static unsigned now_ms(void);
void usb_sim_pace(unsigned sim_ms);
void usb_sim_end(void);

uint32_t pt_us(void) { return (uint32_t)(cpu.cyc * 1000000ull / 3579545u); }
uint32_t pt_lock(void) { return 0; }
void pt_unlock(uint32_t s) { (void)s; }

// ---------------- the platform of the cartridge ----------------
static char saved_pc[64];
uint32_t plat_ms(void) { return now_ms(); }
void plat_load_pc(char *out, int size) { snprintf(out, (size_t)size, "%s", saved_pc); }
static int amp_restart_ms = -1;
void plat_to_picoamp(uint32_t delay_ms) { if (amp_restart_ms < 0) { amp_restart_ms = (int)(now_ms() + delay_ms); printf("[%6u ms] the cartridge restarts as PicoAmp in %u ms\n", now_ms(), (unsigned)delay_ms); } }
void plat_save_pc(const char *pc) { snprintf(saved_pc, sizeof saved_pc, "%s", pc); printf("[%6u ms] the cartridge saved the PC's address: %s\n", now_ms(), pc); }

// ---------------- the pretend PC ----------------
static FILE *rgb_file;          // the video's frames, 128 x 72 RGB (else a test picture)
static char cmd_log[2048];
static unsigned pc_pictures, pc_bytes;

typedef struct { vstream *v; vs_crop crop; uint32_t next, info_at, frame; bool video, crop_on; int bw, bh; char src[24]; FILE *fp; long left, pos; bool grow; } pcconn_t;
// PicoAmp's outbox (the movie window): the files in $SIM_OUTBOX; $SIM_CUT: the first
// /movies/get ends after that many bytes (a lost link: the cartridge goes on later)
static char outbox_done[1024];
static long sim_cut = -1;
static unsigned movie_gets;

// the PC's sources: "screen" 1920 x 1080 all video; "w42" a 640 x 480 player
// window with still parts around a 16:9 video at (40, 60) 560 x 315; "w77"
// the same, dark (for the contrast)
static void video_px(int u, int v, uint32_t t, uint8_t *p, bool dark)
{
    static const uint8_t bars[8][3] = { { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
                                        { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };
    if (rgb_file)
    {
        static uint8_t fr[128 * 72 * 3];
        static uint32_t at = ~0u;
        if (t / 40 != at) { at = t / 40; if (fread(fr, 1, sizeof fr, rgb_file) != sizeof fr) { rewind(rgb_file); (void)!fread(fr, 1, sizeof fr, rgb_file); } }
        memcpy(p, fr + ((v * 72 / 1024) * 128 + u * 128 / 1024) * 3, 3);
    }
    else
    {
        if (v < 682) memcpy(p, bars[(u + (int)(t / 4 % 1024u)) % 1024 * 8 / 1024], 3);
        else { uint8_t g = (uint8_t)((u + (int)(t / 4 % 1024u)) % 1024 / 4); p[0] = g; p[1] = g; p[2] = (uint8_t)(255 - g); }
        int bu = (int)(t / 2 % 1024u), bv = (int)(t / 3 % 2048u);
        if (bv >= 1024) bv = 2047 - bv;
        int du = u - bu, dv = (v - bv) * 9 / 16;
        if (du * du + dv * dv < 90 * 90) { p[0] = 255; p[1] = 128; p[2] = 0; }
        if (abs(u - (int)(t % 1024u)) < 6) p[0] = p[1] = p[2] = 255;
    }
    if (dark) { p[0] = (uint8_t)(20 + p[0] / 5); p[1] = (uint8_t)(20 + p[1] / 5); p[2] = (uint8_t)(20 + p[2] / 5); }
}

// "w55": a calm scene: a still picture with grain (a video file's noise) and a
// small ball going by
static void calm_px(int u, int v, uint32_t t, uint8_t *p)
{
    static uint32_t seed = 1;
    int r = 60 + u / 6 + v / 12, g = 90 + (v / 5) % 120, b = 140 - u / 10 + ((u / 64 + v / 64) % 2) * 40;
    int bu = (int)(t / 4 % 1024u), dv = v - 600, du = u - bu;
    if (du * du + dv * dv < 60 * 60) { r = 250; g = 220; b = 40; }
    seed = seed * 1103515245u + 12345u;
    int n = (int)((seed >> 16) % 21) - 10;
    p[0] = (uint8_t)(r + n < 0 ? 0 : r + n > 255 ? 255 : r + n);
    p[1] = (uint8_t)(g + n < 0 ? 0 : g + n > 255 ? 255 : g + n);
    p[2] = (uint8_t)(b + n < 0 ? 0 : b + n > 255 ? 255 : b + n);
}

static void src_size(const char *src, int *w, int *h) { if (!strcmp(src, "screen")) { *w = 1920; *h = 1080; } else { *w = 640; *h = 480; } }

static void grab(const char *src, uint8_t *rgb, int w, int h, int x0, int y0, int cw, int ch, uint32_t t)
{
    bool win = strcmp(src, "screen") != 0, dark = !strcmp(src, "w77"), calm = !strcmp(src, "w55");
    int sw, sh;
    src_size(src, &sw, &sh);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
        {
            int sx = x0 + (i * cw + cw / 2) / w, sy = y0 + (j * ch + ch / 2) / h;
            uint8_t *p = rgb + ((size_t)j * w + i) * 3;
            if (!win) { video_px(sx * 1024 / sw, sy * 1024 / sh, t, p, false); continue; }
            if (sx >= 40 && sx < 600 && sy >= 60 && sy < 375)
            {
                if (calm) calm_px((sx - 40) * 1024 / 560, (sy - 60) * 1024 / 315, t, p);
                else video_px((sx - 40) * 1024 / 560, (sy - 60) * 1024 / 315, t, p, dark);
                continue;
            }
            uint8_t g = sy < 40 ? 60 : 200;
            if (sy > 400 && sy < 440 && (sx / 40) % 2) g = 120;
            p[0] = p[1] = p[2] = g;
        }
}

static int qint(const char *req, const char *key, int def)
{
    const char *q = strstr(req, key);
    return q ? atoi(q + strlen(key)) : def;
}

// a file with Range (bytes=a- or bytes=-n), paced by pc_tick
// the pretend PicoAmp's folder: its entries, sorted as PicoAmp 1.14 sorts them
typedef struct { char name[200]; bool dir; long size, mtime, ms; int scr; } fk_ent;
static char fk_key = 'n';
static int fk_cmp(const void *a, const void *b)
{
    const fk_ent *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    long p = 0, q = 0;
    if (!x->dir)
        switch (fk_key)
        {
        case 'd': p = y->mtime; q = x->mtime; break;
        case 's': p = y->size; q = x->size; break;
        case 'l': p = y->ms; q = x->ms; break;
        case 'v': p = x->scr; q = y->scr; break;
        }
    if (p != q) return p < q ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void send_file(fesp_conn_t *c, const char *req, const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) { fesp_outs(c, "HTTP/1.0 404 Not Found\r\n\r\n"); fesp_close(c); return; }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp), a = 0, b = size - 1;
    const char *rg = strcasestr(req, "\nRange: bytes=");
    bool part = false;
    if (rg)
    {
        rg += 14;
        if (*rg == '-') { long n = atol(rg + 1); a = n < size ? size - n : 0; }
        else a = atol(rg);
        part = true;
    }
    if (a >= size) { fesp_outs(c, "HTTP/1.0 416 Range Not Satisfiable\r\n\r\n"); fesp_close(c); fclose(fp); return; }
    fseek(fp, a, SEEK_SET);
    pcconn_t *p = calloc(1, sizeof *p);
    p->fp = fp;
    p->left = b - a + 1;
    *fesp_user(c) = p;
    char h[200];
    if (part) snprintf(h, sizeof h, "HTTP/1.0 206 Partial Content\r\nContent-Length: %ld\r\nContent-Range: bytes %ld-%ld/%ld\r\n\r\n", b - a + 1, a, b, size);
    else snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Length: %ld\r\n\r\n", size);
    fesp_outs(c, h);
    char nm[120];
    sscanf(req + 4, "%119s", nm);
    printf("[%6u ms] %s %s (from %ld)\n", now_ms(), c ? "serves" : "", nm, a);
}

// YouTube as PicoAmp makes it ($SIM_NASFILM stands for the video): 2 s fetching,
// 1 s its sound, then the movie at twice its speed (the file grows)
static uint32_t yt_t0;
static char yt_id[24];
static long yt_size(void)
{
    FILE *f = fopen(getenv("SIM_NASFILM") ? getenv("SIM_NASFILM") : "", "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}
static long yt_made(uint32_t t)
{
    if (!yt_id[0] || t - yt_t0 < 3000) return 0;
    long n = (long)((uint64_t)(t - yt_t0 - 3000) * (uint64_t)yt_size() / 20000u);
    return n > yt_size() ? yt_size() : n;
}

static void pc_serve(fesp_conn_t *c, const char *req, size_t len)
{
    (void)len;
    if (strstr(req, "GET /speed?kb="))
    {
        // the WiFi test: random bytes, as many as asked
        long kb = atol(strstr(req, "kb=") + 3);
        if (kb <= 0) { fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r\nok\n"); fesp_close(c); return; }
        pcconn_t *p = calloc(1, sizeof *p);
        p->fp = fopen("/dev/urandom", "rb");
        p->left = kb * 1024;
        *fesp_user(c) = p;
        char h[120];
        snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Length: %ld\r\n\r\n", kb * 1024);
        fesp_outs(c, h);
        printf("[%6u ms] the PC: the speed test, %ld KB\n", now_ms(), kb);
        return;
    }
    if (strstr(req, "GET /movies/delete?path="))
    {
        printf("[%6u ms] the PC: deletes %.60s\n", now_ms(), strstr(req, "path=") + 5);
        fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nok\n");
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /movies/keep?path="))
    {
        char r[200] = "";
        sscanf(strstr(req, "path=") + 5, "%199[^ ]", r);
        printf("[%6u ms] the PC: keeps %s\n", now_ms(), r);
        fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nok Kept film.PTV\n");
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /movies/playlists"))
    {
        // the PC's playlists (Videos\\PicoTube\\Playlists)
        fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nl Party\nl Road trip\n");
        printf("[%6u ms] the PC: its playlists\n", now_ms());
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /movies/playlist?"))
    {
        // one of them: its lines (the PC's movie, YouTube's), 2 skipped
        fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\n"
                     "t\ty\t43000\tv3cats\tA film about cats, number 3\n"
                     "t\tp\t30000\tKept.PTV\tThe PC's film\n"
                     "t\ty\t44000\tv4cats\tA film about cats, number 4\n"
                     "s 2\n");
        printf("[%6u ms] the PC: a playlist (%.40s)\n", now_ms(), strstr(req, "name="));
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /movies/yt/thumbs"))
    {
        // the covers: w x h each, a colour of its own with stripes (as SCREEN 8 bytes)
        int w = 80, h = 45, n = 1;
        const char *q = strstr(req, "w="); if (q) w = atoi(q + 2);
        q = strstr(req, "&h="); if (q) h = atoi(q + 3);
        q = strstr(req, "ids=");
        if (q) for (const char *p = q; *p && *p != ' '; p++) if (*p == '%' && p[1] == '2' && (p[2] == 'C' || p[2] == 'c')) n++;
        char hd[160];
        snprintf(hd, sizeof hd, "HTTP/1.0 200 OK\r\nContent-Length: %d\r\n\r\n", n * w * h);
        fesp_outs(c, hd);
        static uint8_t px[80 * 45];
        for (int i = 0; i < n; i++)
        {
            for (int k = 0; k < w * h && k < (int)sizeof px; k++) px[k] = (uint8_t)(((i * 37 + 0x24) & 0xE0) | ((i * 3 + 2) << 2 & 0x1C) | ((k / w / 6) & 1 ? 3 : 0));
            fesp_out(c, px, (size_t)(w * h));
        }
        printf("[%6u ms] the PC: %d covers %dx%d\n", now_ms(), n, w, h);
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /movies/yt/"))
    {
        uint32_t t = now_ms();
        char line[300], id[24] = "", words[64] = "";
        const char *q = strstr(req, "id=");
        if (q) sscanf(q + 3, "%23[^ &]", id);
        q = strstr(req, "q=");
        if (q) sscanf(q + 2, "%63[^ &]", words);
        if (strstr(req, "GET /movies/yt/search"))
        {
            fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n\n");
            if (!strcmp(words, "nothing")) fesp_outs(c, "e NOTHING FOUND\n");
            else
            {
                int pg = strstr(req, "&p=") ? atoi(strstr(req, "&p=") + 3) : 1;
                for (int i = (pg - 1) * 15 + 1; i <= pg * 15; i++)
                {
                    snprintf(line, sizeof line, "y v%d%s %d A film about %s, number %d\n", i, words, 40000 + i * 1000, words[0] ? words : "the clipboard", i);
                    fesp_outs(c, line);
                }
            }
            printf("[%6u ms] the PC: YouTube search '%s' (%.8s)\n", t, words, strstr(req, "&p=") ? strstr(req, "&p=") : "");
        }
        else if (strstr(req, "GET /movies/yt/get"))
        {
            snprintf(yt_id, sizeof yt_id, "%s", id);
            yt_t0 = t;
            fesp_outs(c, strstr(req, "&p=1") && !(getenv("SIM_OLD_PC") && *getenv("SIM_OLD_PC")) ? "HTTP/1.0 200 OK\r\n\r\nok p\n" : "HTTP/1.0 200 OK\r\n\r\nok\n");
            printf("[%6u ms] the PC: makes YouTube's %s (%.40s)\n", t, id, strchr(strstr(req, "id="), '&') ? strchr(strstr(req, "id="), '&') : "");
        }
        else if (strstr(req, "GET /movies/yt/keep"))
        {
            // G: the preview kept (made: "ok NAME"; else "later")
            int made = yt_id[0] && !strcmp(id, yt_id) && yt_made(t) >= yt_size();
            if (!yt_id[0] || strcmp(id, yt_id)) snprintf(line, sizeof line, "HTTP/1.0 200 OK\r\n\r\ne NOT THE ONE THE PC MADE LAST\n");
            else if (made) snprintf(line, sizeof line, "HTTP/1.0 200 OK\r\n\r\nok The film %s.PTV\n", id);
            else snprintf(line, sizeof line, "HTTP/1.0 200 OK\r\n\r\nlater\n");
            fesp_outs(c, line);
            printf("[%6u ms] the PC: keep %s: %s", t, id, strstr(line, "\r\n\r\n") + 4);
        }
        else if (strstr(req, "GET /movies/yt/status"))
        {
            long made = yt_made(t), size = yt_size();
            uint32_t el = t - yt_t0;
            const char *ph = !yt_id[0] ? "idle" : el < 2000 ? "fetch" : el < 3000 ? "sound" : made < size ? "pictures" : "done";
            int pct = el < 2000 ? (int)(el / 20) : el < 3000 ? (int)((el - 2000) / 10) : size ? (int)(made * 100 / size) : 0;
            int ready = el >= 5000 && yt_id[0];
            snprintf(line, sizeof line, "HTTP/1.0 200 OK\r\n\r\n%s %d %d 40000\nThe film %s\nPictures ...\n", ph, pct, ready, yt_id);
            fesp_outs(c, line);
        }
        else if (strstr(req, "GET /movies/yt/file"))
        {
            const char *rg = strcasestr(req, "\nRange: bytes=");
            if (rg && rg[14] == '-') { fesp_outs(c, "HTTP/1.0 416 Range Not Satisfiable\r\n\r\n"); fesp_close(c); return; }
            if (strcmp(id, yt_id)) { fesp_outs(c, "HTTP/1.0 404 Not Found\r\n\r\n"); fesp_close(c); return; }
            pcconn_t *p = calloc(1, sizeof *p);
            p->fp = fopen(getenv("SIM_NASFILM"), "rb");
            p->grow = true;
            p->pos = rg ? atol(rg + 14) : 0;
            *fesp_user(c) = p;
            fesp_outs(c, "HTTP/1.0 206 Partial Content\r\nContent-Type: application/x-picotube\r\n\r\n");
            printf("[%6u ms] the PC: YouTube's movie as it grows (from %ld, made %ld)\n", t, p->pos, yt_made(t));
            return;
        }
        else fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nok\n");
        fesp_close(c);
        return;
    }
    if (strstr(req, "GET /video/sources "))
    {
        fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nX-PicoTube: 1\r\n\r\n"
                     "screen\tThe whole screen 1920x1080\nw42\tVLC media player - film.mp4\nw77\tA dark film - Media Player\n"
                     "w55\tA calm scene - VLC media player\n");
        fesp_close(c);
    }
    else if (strstr(req, "GET /video?src="))
    {
        pcconn_t *p = calloc(1, sizeof *p);
        p->v = vs_new();
        p->video = true;
        sscanf(strstr(req, "src=") + 4, "%23[^ &]", p->src);
        const char *m = strstr(req, "mode=");
        int screen = 5;
        p->bw = 128; p->bh = 106;
        if (m && !strncmp(m + 5, "s5l", 3)) { p->bw = 192; p->bh = 144; }
        else if (m && !strncmp(m + 5, "s8", 2)) screen = 8;
        p->crop_on = qint(req, "crop=", 1) != 0;
        vs_options(p->v, screen, qint(req, "bri=", 0));
        vs_still(p->v, qint(req, "still=", 1));
        *fesp_user(c) = p;
        fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: application/x-picotube\r\nX-PicoTube: 1\r\n\r\nPTV1");
        char line[120];
        sscanf(req + 4, "%119s", line);
        printf("[%6u ms] the PC: %s\n", now_ms(), line);
    }
    else if (strstr(req, "GET /movies/list") || strstr(req, "GET /movies/file"))
    {
        // the movie folder ($SIM_MOVIES), as PicoAmp for Windows serves it
        const char *dir = getenv("SIM_MOVIES");
        char rel[256] = "", tmp[256] = "";
        const char *q = strstr(req, "path=");
        if (q) sscanf(q + 5, "%255[^ &]", tmp);
        int o = 0;
        for (char *x = tmp; *x && o < 255; x++)
        {
            if (*x == '%' && x[1] && x[2]) { unsigned v; sscanf(x + 1, "%2x", &v); rel[o++] = (char)v; x += 2; }
            else rel[o++] = *x;
        }
        rel[o] = 0;
        char full[700];
        snprintf(full, sizeof full, "%s/%s", dir ? dir : ".", rel);
        if (strstr(req, "GET /movies/file")) { send_file(c, req, full); return; }
        fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n");
        // (as PicoAmp 1.14: &sort= n d s l v, &from=, &n= a page, then "+ NEXT"; each movie's
        // pretend length its size / 50, its screen 8 or 5 by its name, "t" the file's day)
        DIR *d = opendir(full);
        struct dirent *e;
        static fk_ent fk[200];
        int n = 0;
        while (d && (e = readdir(d)) && n < 200)
        {
            if (e->d_name[0] == '.') continue;
            char f2[1000];
            struct stat st;
            snprintf(f2, sizeof f2, "%s/%s", full, e->d_name);
            if (stat(f2, &st)) continue;
            size_t l = strlen(e->d_name);
            fk_ent *k = &fk[n];
            k->dir = S_ISDIR(st.st_mode);
            if (!k->dir && !(l > 4 && !strcasecmp(e->d_name + l - 4, ".ptv"))) continue;
            snprintf(k->name, sizeof k->name, "%s", e->d_name);
            k->size = (long)st.st_size;
            k->mtime = (long)st.st_mtime;
            k->ms = k->size / 50;
            k->scr = (e->d_name[0] & 1) ? 5 : 8;
            n++;
        }
        if (d) closedir(d);
        char a[16] = "";
        const char *qs = strstr(req, "sort=");
        fk_key = qs ? qs[5] : 'n';
        qsort(fk, (size_t)n, sizeof *fk, fk_cmp);
        long from = (qs = strstr(req, "from=")) ? atol(qs + 5) : 0, page = (qs = strstr(req, "&n=")) ? atol(qs + 3) : 0;
        (void)a;
        long to = page > 0 && from + page < n ? from + page : n;
        for (long i = from; i < to; i++)
        {
            char line[500];
            if (fk[i].dir) snprintf(line, sizeof line, "d %s\n", fk[i].name);
            else
            {
                struct tm tm;
                time_t t = (time_t)fk[i].mtime;
                localtime_r(&t, &tm);
                snprintf(line, sizeof line, "f %ld %ld %s\ni %d %d %d 0 0 0\nt %04d%02d%02d\n", fk[i].size, fk[i].ms, fk[i].name,
                         fk[i].scr, fk[i].scr == 8 ? 128 : 192, fk[i].scr == 8 ? 106 : 144, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            }
            fesp_outs(c, line);
        }
        if (page > 0 && to < n) { char l[32]; snprintf(l, sizeof l, "+ %ld\n", to); fesp_outs(c, l); }
        fesp_close(c);
        printf("[%6u ms] the PC: its movie folder '%s'\n", now_ms(), rel);
    }
    else if (strstr(req, "GET /movies/"))
    {
        const char *ob = getenv("SIM_OUTBOX");
        char name[128] = "", path[600], tmp[256];
        const char *f = strstr(req, "f=");
        if (f)
        {
            sscanf(f + 2, "%255[^ &]", tmp);
            int o = 0;
            for (char *q = tmp; *q && o < 127; q++)       // (web_escape: + and %xx)
            {
                if (*q == '+') name[o++] = ' ';
                else if (*q == '%' && q[1] && q[2]) { unsigned v; sscanf(q + 1, "%2x", &v); name[o++] = (char)v; q += 2; }
                else name[o++] = *q;
            }
            name[o] = 0;
        }
        char key[140];
        snprintf(key, sizeof key, "|%s|", name);
        snprintf(path, sizeof path, "%s/%s", ob ? ob : ".", name);
        if (strstr(req, "GET /movies/outbox"))
        {
            fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n");
            const char *order[] = { ".MP3", ".PTV" };
            for (int pass = 0; pass < 2 && ob; pass++)
            {
                DIR *d = opendir(ob);
                struct dirent *e;
                while (d && (e = readdir(d)))
                {
                    size_t l = strlen(e->d_name);
                    char k2[300];
                    snprintf(k2, sizeof k2, "|%s|", e->d_name);
                    if (l < 5 || strcmp(e->d_name + l - 4, order[pass]) || strstr(outbox_done, k2)) continue;
                    char full[700], line[400];
                    snprintf(full, sizeof full, "%s/%s", ob, e->d_name);
                    struct stat st;
                    stat(full, &st);
                    snprintf(line, sizeof line, "%ld\t%s\n", (long)st.st_size, e->d_name);
                    fesp_outs(c, line);
                }
                if (d) closedir(d);
            }
            fesp_close(c);
            printf("[%6u ms] the PC: its outbox\n", now_ms());
        }
        else if (strstr(req, "GET /movies/done"))
        {
            size_t o = strlen(outbox_done);
            snprintf(outbox_done + o, sizeof outbox_done - o, "%s", key);
            fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nok\n");
            fesp_close(c);
            printf("[%6u ms] the PC: the card has %s\n", now_ms(), name);
        }
        else
        {
            long off = atol(strstr(req, "o=") ? strstr(req, "o=") + 2 : "0");
            FILE *fp = fopen(path, "rb");
            if (!fp) { fesp_outs(c, "HTTP/1.0 404 Not Found\r\n\r\n"); fesp_close(c); return; }
            fseek(fp, 0, SEEK_END);
            long size = ftell(fp);
            fseek(fp, off, SEEK_SET);
            pcconn_t *p = calloc(1, sizeof *p);
            p->fp = fp;
            p->left = size - off;
            if (sim_cut < 0 && getenv("SIM_CUT") && !movie_gets) sim_cut = atol(getenv("SIM_CUT"));
            if (sim_cut > 0 && !movie_gets && p->left > sim_cut) p->left = sim_cut;
            movie_gets++;
            *fesp_user(c) = p;
            char h[160];
            snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Length: %ld\r\n\r\n", size - off);
            fesp_outs(c, h);
            printf("[%6u ms] the PC: %s from %ld (%ld bytes)\n", now_ms(), name, off, p->left);
        }
    }
    else if (strstr(req, "GET /cmd?"))
    {
        const char *q = strstr(req, "?") + 1;
        size_t l = strcspn(q, " ");
        size_t o = strlen(cmd_log);
        snprintf(cmd_log + o, sizeof cmd_log - o, "%.*s | ", (int)l, q);
        fesp_outs(c, "HTTP/1.0 200 OK\r\n\r\nok\n");
        fesp_close(c);
    }
    else { fesp_outs(c, "HTTP/1.0 404 Not Found\r\n\r\n"); fesp_close(c); }
}

// ---------------- a media server in the network (UPnP / DLNA): "Test NAS", 10.0.0.7:8200
static const char *ssdp(const uint8_t ip[4], uint16_t port, const char *msg, size_t n, uint8_t *from)
{
    (void)n;
    if (ip[0] != 239 || port != 1900 || !strstr(msg, "M-SEARCH") || !strstr(msg, "MediaServer")) return NULL;
    *from = 7;
    printf("[%6u ms] the NAS: an SSDP search\n", now_ms());
    return "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nLOCATION: http://10.0.0.7:8200/rootDesc.xml\r\n"
           "ST: urn:schemas-upnp-org:device:MediaServer:1\r\nUSN: uuid:test::urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
}

static void nas_serve(fesp_conn_t *c, const char *req, size_t len)
{
    (void)len;
    if (strstr(req, "GET /rootDesc.xml "))
    {
        fesp_outs(c, "HTTP/1.0 200 OK\r\nContent-Type: text/xml\r\n\r\n<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\">"
                     "<device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType><friendlyName>Test NAS</friendlyName>"
                     "<serviceList><service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>/ctl/CM</controlURL></service>"
                     "<service><serviceType>urn:schemas-upnp-org:service:ContentDirectory:1</serviceType><controlURL>/ctl/ContentDir</controlURL></service>"
                     "</serviceList></device></root>");
        fesp_close(c);
        printf("[%6u ms] the NAS: its description\n", now_ms());
    }
    else if (strstr(req, "POST /ctl/ContentDir ") && strstr(req, "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\""))
    {
        bool top = strstr(req, "<ObjectID>0</ObjectID>") != NULL;
        const char *didl = top
            ? "&lt;DIDL-Lite&gt;&lt;container id=&quot;64&quot; parentID=&quot;0&quot;&gt;&lt;dc:title&gt;Movies &amp;amp; more&lt;/dc:title&gt;&lt;/container&gt;&lt;/DIDL-Lite&gt;"
            : "&lt;DIDL-Lite&gt;&lt;item id=&quot;64$1&quot;&gt;&lt;dc:title&gt;A song&lt;/dc:title&gt;&lt;res protocolInfo=&quot;http-get:*:audio/mpeg:*&quot;&gt;http://10.0.0.7:8200/MediaItems/1.mp3&lt;/res&gt;&lt;/item&gt;"
              "&lt;item id=&quot;64$2&quot;&gt;&lt;dc:title&gt;The NAS film.PTV&lt;/dc:title&gt;&lt;res size=&quot;100&quot; protocolInfo=&quot;http-get:*:application/octet-stream:*&quot;&gt;http://10.0.0.7:8200/MediaItems/2.ptv&lt;/res&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;";
        char b[3000];
        snprintf(b, sizeof b, "HTTP/1.0 200 OK\r\nContent-Type: text/xml\r\n\r\n<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
                 "<u:BrowseResponse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><Result>%s</Result><NumberReturned>%d</NumberReturned>"
                 "<TotalMatches>%d</TotalMatches></u:BrowseResponse></s:Body></s:Envelope>", didl, top ? 1 : 2, top ? 1 : 2);
        fesp_outs(c, b);
        fesp_close(c);
        printf("[%6u ms] the NAS: Browse %s\n", now_ms(), top ? "0" : "64");
    }
    else if (strstr(req, "GET /MediaItems/2.ptv ")) send_file(c, req, getenv("SIM_NASFILM") ? getenv("SIM_NASFILM") : "none");
    else { fesp_outs(c, "HTTP/1.0 404 Not Found\r\n\r\n"); fesp_close(c); }
}

static void pc_tick(fesp_conn_t *c, uint32_t t)
{
    pcconn_t *p = *fesp_user(c);
    if (p && p->fp && p->grow)
    {
        // (as much as is made; the end when it is all made and sent)
        if (fesp_pending(c) > 8192) return;
        long made = yt_made(t), k = made - p->pos;
        if (k > 4096) k = 4096;
        if (k > 0)
        {
            uint8_t b[4096];
            fseek(p->fp, p->pos, SEEK_SET);
            k = (long)fread(b, 1, (size_t)k, p->fp);
            if (k > 0) { fesp_out(c, b, (size_t)k); p->pos += k; }
        }
        if (made >= yt_size() && p->pos >= made) { fclose(p->fp); p->fp = NULL; fesp_close(c); printf("[%6u ms] the PC: YouTube's movie all sent\n", t); }
        return;
    }
    if (p && p->fp)
    {
        if (fesp_pending(c) > 8192) return;
        uint8_t b[4096];
        long k = p->left < 4096 ? p->left : 4096;
        k = (long)fread(b, 1, (size_t)k, p->fp);
        if (k > 0) { fesp_out(c, b, (size_t)k); p->left -= k; }
        if (k <= 0 || !p->left) { fclose(p->fp); p->fp = NULL; fesp_close(c); }
        return;
    }
    if (!p || !p->video) return;
    if (fesp_pending(c) > 8192 || (int32_t)(t - p->next) < 0) return;      // (its send buffer)
    p->next = t + 40;
    static uint8_t rgb[VS_MAX_W * VS_MAX_H * 3], small[64 * 64 * 3], out[32768];
    int sw, sh, w, h, x = 0, y = 0;
    src_size(p->src, &sw, &sh);
    int cw = sw, ch = sh, r[4];
    if (p->crop_on && p->frame++ % 2 == 0)
    {
        int aw = 64, ah = 64 * sh / sw;
        grab(p->src, small, aw, ah, 0, 0, sw, sh, t);
        vs_crop_feed(&p->crop, small, aw, ah);
    }
    if (p->crop_on && vs_crop_get(&p->crop, r))
    {
        x = sw * r[0] / 1000; y = sh * r[1] / 1000;
        cw = sw * r[2] / 1000 - x; ch = sh * r[3] / 1000 - y;
    }
    vs_fit(cw, ch, p->bw, p->bh, &w, &h);
    grab(p->src, rgb, w, h, x, y, cw, ch, t);
    size_t n = vs_encode(p->v, rgb, w, h, t, out, sizeof out);
    {
        uint8_t *q = out + n;                   // the PC's time (as PicoAmp sends it)
        q[0] = 'T'; q[1] = 5; q[2] = 0; q[3] = 12; q[4] = 0; q[5] = 3; q[6] = 0; q[7] = 'S';
        n += 8;
    }
    if (t - p->info_at >= 1000)
    {
        char inf[100];
        snprintf(inf, sizeof inf, "Artist - A film on the PC\nPLAY   %u:%02u / 3:45  VOL 60", t / 60000, t / 1000 % 60);
        n += vs_info(inf, out + n, sizeof out - n);
        p->info_at = t;
    }
    fesp_out(c, out, n);
    pc_pictures++;
    pc_bytes += (unsigned)n;
}

static void pc_gone(fesp_conn_t *c)
{
    pcconn_t *p = *fesp_user(c);
    if (p) { if (p->fp) fclose(p->fp); if (p->v) vs_free(p->v); free(p); *fesp_user(c) = NULL; }
}

// ---------------- VDP ----------------
static struct
{
    uint8_t reg[64], vram[131072], pal[16][2];
    uint32_t addr;
    int latch;
    uint8_t first;
    int pal_first, pal_idx;
    uint8_t pal_b0;
    int screen;
    int frame_flag;
    unsigned flips, fills;
} vdp;

static void vdp_cmd(void)
{
    uint8_t *r = vdp.reg;
    int cmd = r[46] >> 4;
    if (cmd != 0xC) { fprintf(stderr, "VDP command %X not modelled\n", cmd); return; }
    int dx = r[36] | (r[37] & 1) << 8, dy = r[38] | (r[39] & 3) << 8;
    int nx = r[40] | (r[41] & 1) << 8, ny = r[42] | (r[43] & 3) << 8;
    if (nx == 0) nx = 512;
    if (ny == 0) ny = 1024;
    int rb = vdp.screen == 5 ? 128 : 256, nib = vdp.screen == 5 || vdp.screen == 7;
    int bx0 = nib ? dx / 2 : dx, bx1 = nib ? (dx + nx) / 2 : dx + nx;
    for (int y = dy; y < dy + ny; y++)
        for (int x = bx0; x < bx1 && x < rb; x++)
            vdp.vram[((uint32_t)y * rb + x) & 0x1FFFF] = r[44];
    vdp.fills++;
}

static void sync_flip(uint8_t r2);
static void vdp_out(uint8_t port, uint8_t v)
{
    switch (port)
    {
    case 0x98:
        vdp.vram[vdp.addr] = v;
        vdp.addr = (vdp.addr + 1) & 0x1FFFF;
        vdp.latch = 0;
        break;
    case 0x99:
        if (!vdp.latch)
        {
            vdp.first = v;
            vdp.latch = 1;
            // SIM_VDPQUIRK: as the TMS99x8 (and, it seems, the V99x8): the first byte
            // goes into the VRAM address's low byte at once, so a register write
            // in the middle of a copy moves where its next bytes go
            static int quirk = -1;
            if (quirk < 0) quirk = getenv("SIM_VDPQUIRK") != NULL;
            if (quirk) vdp.addr = (vdp.addr & ~0xFFu) | v;
            break;
        }
        vdp.latch = 0;
        if (v & 0x80)
        {
            int n = v & 0x3F;
            vdp.reg[n] = vdp.first;
            if (n == 2) { vdp.flips++; sync_flip(vdp.first); }
            if (n == 16) vdp.pal_first = 1, vdp.pal_idx = vdp.first & 15;
        }
        else vdp.addr = ((uint32_t)(vdp.reg[14] & 7) << 14) | ((uint32_t)(v & 0x3F) << 8) | vdp.first;
        break;
    case 0x9A:
        if (vdp.pal_first) { vdp.pal_b0 = v; vdp.pal_first = 0; }
        else
        {
            vdp.pal[vdp.pal_idx][0] = vdp.pal_b0;
            vdp.pal[vdp.pal_idx][1] = v;
            vdp.pal_idx = (vdp.pal_idx + 1) & 15;
            vdp.pal_first = 1;
        }
        break;
    case 0x9B:
    {
        int n = vdp.reg[17] & 0x3F;
        vdp.reg[n] = v;
        if (!(vdp.reg[17] & 0x80)) vdp.reg[17] = (uint8_t)((vdp.reg[17] & 0xC0) | ((n + 1) & 0x3F));
        if (n == 46) vdp_cmd();
        break;
    }
    default: break;
    }
}

static uint8_t vdp_in(uint8_t port)
{
    if (port == 0x98)
    {
        uint8_t v = vdp.vram[vdp.addr];
        vdp.addr = (vdp.addr + 1) & 0x1FFFF;
        return v;
    }
    if (port == 0x99)
    {
        vdp.latch = 0;
        int s = vdp.reg[15] & 15;
        if (s == 0) { uint8_t v = vdp.frame_flag ? 0x80 : 0; vdp.frame_flag = 0; return v; }
        return 0;           // S#2: command engine free
    }
    return 0xFF;
}

static uint8_t vdp_vram_at(uint32_t a) { return vdp.vram[a]; }

// ---------------- memory and ports ----------------
static uint8_t rd(void *u, uint16_t a)
{
    (void)u;
    if ((a >= 0x4000 && a < 0x8000) || (page2_cart && a >= 0x8000 && a < 0xC000)) return pt_read(a);
    return ram[a];
}
static int take_page = -1;
// the sync: each page's picture time (from the slot copied to it), held against the sound
// clock when the page is shown (the flips)
extern int32_t movie_dbg_slot_ms[4];
int32_t movie_dbg_clock(void);
static int32_t page_ms[4] = { -1, -1, -1, -1 };
static int64_t sync_sum;
static unsigned sync_n;
static void sync_flip(uint8_t r2)
{
    int pg = (r2 >> 5) & 3;
    int32_t c = movie_dbg_clock();
    if (c < 1000 || page_ms[pg] < 0) return;
    sync_sum += c - page_ms[pg];             // (> 0: the picture after its sound)
    sync_n++;
}
static void wr(void *u, uint16_t a, uint8_t v)
{
    (void)u;
    if (a == W_TAKE) take_page = v;
    if (a == W_DONE) { int s_ = pt_status[ST_TAKEN_SLOT]; if (take_page >= 0 && take_page < 4 && s_ < 4) page_ms[take_page] = movie_dbg_slot_ms[s_]; check_copy(); }
    if ((a >= 0x4000 && a < 0x8000) || (page2_cart && a >= 0x8000 && a < 0xC000)) { pt_write(a, v); return; }
    if (a >= 0xC000) ram[a] = v;
}
static uint8_t pin(z80 *z, uint8_t p) { (void)z; return vdp_in(p); }
static void pout(z80 *z, uint8_t p, uint8_t v) { (void)z; vdp_out(p, v); }

// ---------------- the check: after each copy, the page holds the picture ----------------
static unsigned checked, wrong_frames, wrong_bytes;

static void check_copy(void)
{
    int slot = pt_status[ST_TAKEN_SLOT], x, y, wb, h, scr;
    if (pt_mode() == VM_BROWSE && slot <= 2 && take_page >= 0)
    {
        // the browser: every row as the cartridge says it wrote it
        uint8_t er[256];
        unsigned bad = 0;
        if (!pcview_dbg_browser_row(slot, take_page, 0, er)) return;
        for (int yy = 0; yy < 212; yy++)
        {
            pcview_dbg_browser_row(slot, take_page, yy, er);
            for (int xx = 0; xx < 256; xx++)
                if (vdp_vram_at(((uint32_t)take_page * 65536u + (uint32_t)yy * 256u + (uint32_t)xx) & 0x1FFFF) != er[xx])
                {
                    bad++;
                    static int shown;
                    if (shown++ < 6) printf("    browser row %d byte %d: VRAM %02X, its rows %02X\n", yy, xx, vdp_vram_at(((uint32_t)take_page * 65536u + (uint32_t)yy * 256u + (uint32_t)xx) & 0x1FFFF), er[xx]);
                }
        }
        checked++;
        if (bad) { wrong_frames++; wrong_bytes += bad; if (wrong_frames <= 3) printf("  CHECK: browser page %d slot %d: %u bytes wrong\n", take_page, slot, bad); }
        return;
    }
    if (pt_mode() != VM_PC && pt_mode() != VM_PC8) return;
    if (slot > 2 || take_page < 0 || !pcview_slot_pic(slot, &x, &y, &wb, &h, &scr)) return;
    const uint8_t *sl = pt_buf + (uint32_t)slot * PT_SLOT_SIZE;
    static uint8_t picbuf[VS_MAX_BYTES];
    pcview_dbg_pic(slot, sl, picbuf);           // (the picture as pcview laid it in the slot: in pieces when big)
    const uint8_t *pic = picbuf;
    unsigned lat = pcview_dbg_line_at(slot);
    uint32_t base = (uint32_t)take_page * (scr == 8 ? 65536u : 32768u), rb = scr == 8 ? 256 : 128;
    unsigned bad = 0;
    for (int r = 0; r < h; r++)
        for (int i = 0; i < wb; i++)
            if (vdp_vram_at((base + (uint32_t)(y + r) * rb + (uint32_t)x + (uint32_t)i) & 0x1FFFF) != pic[r * wb + i]) bad++;
    // the player screen: every row as its state says (but the picture's bytes)
    uint8_t er[256];
    bool player = pcview_dbg_player_row(slot, take_page, 0, er);
    for (int yy = 0; player && yy < 212; yy++)
    {
        pcview_dbg_player_row(slot, take_page, yy, er);
        for (int xx = 0; xx < 256; xx++)
        {
            if (yy >= y && yy < y + h && xx >= x && xx < x + wb) continue;
            if (vdp_vram_at((base + (uint32_t)yy * 256u + (uint32_t)xx) & 0x1FFFF) != er[xx])
            {
                bad++;
                static int shown;
                if (shown++ < 6) printf("    player row %d byte %d: VRAM %02X, its state %02X\n", yy, xx, vdp_vram_at((base + (uint32_t)yy * 256u + (uint32_t)xx) & 0x1FFFF), er[xx]);
            }
        }
    }
    // the text lines too (pcview.c: rows 4, 170, 180, 194, 204, their pixels at 4000h + i * 800h)
    static const int ly[5] = { 4, 170, 180, 194, 204 };
    for (int i = 0; i < 5 && !player; i++)
        for (int r = 0; r < 8 && pcview_dbg_text(slot, i)[0] != 1; r++)        // (a line under a big picture: not drawn)
            for (uint32_t x = 0; x < rb; x++)
                if (vdp_vram_at((base + (uint32_t)(ly[i] + r) * rb + x) & 0x1FFFF) != sl[lat + i * 0x800 + r * rb + x])
                {
                    bad++;
                    static int shown;
                    if (shown++ < 4) printf("    text line %d row %d byte %u: VRAM %02X, frame %02X; the frame's text: \"%s\"\n", i, r, x,
                                            vdp_vram_at((base + (uint32_t)(ly[i] + r) * rb + x) & 0x1FFFF), sl[lat + i * 0x800 + r * rb + x], pcview_dbg_text(slot, i));
                }
    unsigned badpic = 0;
    int fy = -1, fx = -1;
    for (int r = 0; r < h; r++)
        for (int i = 0; i < wb; i++)
            if (vdp_vram_at((base + (uint32_t)(y + r) * rb + (uint32_t)x + (uint32_t)i) & 0x1FFFF) != pic[r * wb + i]) { badpic++; if (fy < 0) { fy = r; fx = i; } }
    checked++;
    if (bad) { wrong_frames++; wrong_bytes += bad; if (wrong_frames <= 3) printf("  CHECK: page %d slot %d: %u bytes wrong (picture %u, first at row %d byte %d of %dx%d)\n", take_page, slot, bad, badpic, fy, fx, wb, h); }
}

// ---------------- keys and text ----------------
typedef struct { const char *keys; unsigned delay_ms; const char *shot; } step_t;
static const step_t script_full[] = {
    { "?", 2500, "start" },                     // the start: the player (no movie); ?: the help
    { "t", 1500, "help" },                      // T: the menu
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },                // the PC's address
    { "w", 1500, "menu" },
    { "2", 1500, "list" },                      // the player window: the video part after a while
    { " \x1c\x1e" "N", 7000, "s5_crop" },        // pause, seek, volume, next (to the PC)
    { "m", 1000, NULL },                        // SCREEN 5 large
    { "m", 6000, "s5_large" },                  // SCREEN 8
    { "z", 6000, "s8_crop" },                   // the whole window
    { "\x1b", 5000, "s8_whole" },
    { "w", 1500, NULL },
    { "3", 1500, NULL },                        // the dark film (SCREEN 8, whole)
    { "m", 6000, "s8_dark" },                   // SCREEN 5 small
    { "z", 6000, "s5_dark" },                   // the part again
    { "bb", 6000, "s5_dark_whole" },            // lighter
    { "\x1b", 6000, "s5_dark_b2" },
    { "w", 1500, NULL },
    { "4", 1500, NULL },                        // the calm scene (SCREEN 5)
    { "mm", 3000, NULL },                       // SCREEN 8
    { "sss", 7000, "calm_s8_still1" },          // still 0
    { "\x1b", 7000, "calm_s8_still0" },
    { "f", 1500, NULL },                        // the player (no movie)
    { "o", 1000, NULL },                        // O: the browser: the card, PicoAmp's first (a link lost)
    { "f", 9000, "br_first" },                  // F: PicoAmp's again (it goes on), then the list
    { "\r", 25000, "br_card" },                 // the first: the one from PicoAmp
    { "o", 6000, "sd_fetched" },                // the player; O: the list (it plays on)
    { "\x1f", 1500, "br_back" },
    { "\r", 1000, NULL },                       // the test film (its sound beside it)
    { ".", 6000, "sd_play" },                   // 10 s on
    { ",", 4000, "sd_seek" },                   // back
    { " ", 3000, "sd_back" },                   // pause
    { "v", 2500, "sd_pause" },                  // the scope
    { "v", 3000, "p_scope" },                   // nothing
    { "v", 1500, "p_vizoff" },                  // the spectrum again
    { "x", 1500, NULL },                        // dark
    { "x", 2000, "p_dark" },
    { "b", 1500, NULL },                        // a black background
    { "k", 2000, "p_black" },                   // counting down
    { "h", 1500, "p_count" },                   // shuffle, repeat, an equalizer, mute: the bottom row
    { "r", 300, NULL },
    { "e", 300, NULL },
    { "m", 300, NULL },
    { "m", 1500, "p_bottom" },
    { "hbbbbbk ", 500, NULL },                  // (back: no shuffle, navy, counting up, playing)
    { "n", 3000, "p_before_next" },             // the next: the movie with its sound inside
    { "o", 6000, "br_v2" },
    { "\x1b", 1500, NULL },                     // ESC: the player again
    { "o", 2000, "back_to_player" },
    { "\x1d", 1500, NULL },                     // the network (the first)
    { "\r", 500, NULL },
    { "\x1f\x1f\x1f", 4000, "br_net" },         // PicoAmp on the PC (after YouTube, the PC's screen, the WiFi test)
    { "\r", 500, NULL },
    { "\x1f", 2000, "br_pc" },
    { "\r", 1000, NULL },
    { ".", 7000, "net_play" },
    { ",", 4000, "net_seek" },
    { "o", 3000, "net_back" },
    { "\x08", 1500, "br_pc2" },                 // BS: the sources
    { "\x1f\x1f\x1f\x1f\x1f", 3000, NULL },     // the NAS
    { "\r", 500, NULL },
    { "\x1f", 3000, "br_nas" },
    { "\r", 500, NULL },
    { "\x1f", 2000, "br_nas2" },
    { "\r", 1000, NULL },
    { "o", 6000, "nas_play" },
    { "?", 1500, "br_end" },                    // ? T: the menu (it stops)
    { "t", 1000, NULL },
    { "3", 1500, NULL },                        // test video, SCREEN 5 window
    { "\x1b", 2500, "test_s5win" },
    { NULL, 500, NULL },
};
// SIM_SCRIPT=end: a movie's end (the next of the list, shuffle, repeat)
// (each step: wait its time, take its shot, then type its keys; \x01: no key)
static const step_t script_end[] = {
    { "o", 12000, NULL },                       // the browser
    { "\x1f\r", 2000, NULL },                    // V2 film (its sound inside, 40 s)
    { "...", 3000, NULL },                      // to 30 s
    { "\x01", 15000, "end_v2" },                // past its end: the next? (the network folder: none) it stays
    { " ", 1000, NULL },                        // at the end, SPACE: from its start again
    { "\x01", 3000, "end_space" },
    { "r", 1000, NULL },                        // repeat on
    { "...", 3000, NULL },
    { "\x01", 15000, "end_rep" },               // past its end: from the start of the list again (Test Film)
    { "...", 3000, NULL },                      // Test Film (its sound beside it)
    { "\x01", 15000, "end_tf" },                // past its end: V2 film
    { "\x01", 500, NULL },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=big (built with -DPT_BIG): each picture size of the test build, N for the next
static const step_t script_big[] = {
    { "o", 3000, NULL },                        // the card: the movies s5l ... s8x133
    { "\r", 3500, "b1" },
    { "n", 3500, "b2" },
    { "n", 3500, "b3" },
    { "n", 3500, "b4" },
    { "n", 3500, "b5" },
    { "n", 3500, "b6" },
    { "n", 3500, "b7" },
    { "n", 3500, "b8" },
    { "\x01", 3500, "b9" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=pcsort: a big folder of PicoAmp on the PC (SIM_MOVIES: 45 movies): 32 a
// page, More, O for the order (the last column the date, the screen)
static const step_t script_pcsort[] = {
    { "?", 2500, NULL },                        // ? T: the menu, A: the PC's address
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },                        // the player
    { "o", 3000, NULL },                        // the browser: the card
    { "\x1d\r", 12000, "ps_sources" },          // the network
    { "\x1f\x1f\x1f\x1f\x1f\x1f\r", 4000, "ps_name" },   // PicoAmp: its folder, by name
    { "\x1c\x1c", 1500, "ps_name_end" },        // its last: More
    { "o", 4000, "ps_date" },                   // O: by the date added
    { "o", 4000, "ps_size" },
    { "o", 4000, "ps_len" },
    { "o", 4000, "ps_scr" },
    { "\x1c\x1c\r", 4000, "ps_more" },          // More: 33-45
    { "\x1c\x1c\r", 4000, "ps_prev" },          // Previous ones
    { "o", 4000, "ps_name2" },                  // O: by the name again
    { "\x01", 500, NULL },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=anew: E on a YouTube result: asked first (another key: not), then Y: the
// PC makes it anew (new=1)
static const step_t script_anew[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, NULL },
    { "\x1d\r", 12000, NULL },
    { "\r", 9000, NULL },                        // YouTube: the search box
    { "cats\r", 4000, NULL },
    { "e", 1500, NULL },                          // E: asked
    { "n", 1500, "an_ask" },                      // another key: not
    { "e", 1500, "an_no" },
    { "y", 3000, "an_ask2" },                     // Y: made anew
    { "\x01", 3000, "an_making" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=end2: a card movie's end, no queue, no playlist: the list's next (B), then
// with repeat the first again (A)
static const step_t script_end2[] = {
    { "o", 3000, NULL },                        // the card: ... .., A, B
    { "\r", 3000, NULL },                       // A (2 s), then B by itself
    { "r", 8000, "e2_b" },                      // B at its end (2/2); repeat on
    { " ", 500, NULL },                         // SPACE: B again; at its end with repeat: A
    { "\x01", 3500, "e2_a" },
    { "\x01", 500, NULL },
};

// SIM_SCRIPT=mouse: the player and the browser by the mouse
static const step_t script_mouse[] = {
    { "\xF0\x96\x14\x01", 3000, "m_start" },      // the title: the browser
    { "\xF0\x28\x1E\x01", 12000, "m_list" },      // the second entry (V2 film): chosen
    { "\xF0\x28\x1E\x01", 1500, "m_chosen" },     // again: it plays
    { "\xF0\x7C\x28\x01", 5000, "m_play" },       // the seek bar's middle: 20 s
    { "\xF0\xD2\xCE\x01", 2000, "m_seek" },       // the volume's 2nd block
    { "\xF0\x46\xCE\x01", 1000, NULL },          // SHF
    { "\xF0\x64\xCE\x01", 1000, NULL },          // REP
    { "\xF0\x8C\xCE\x01", 1000, NULL },          // EQ
    { "\xF0\x80\x64\x01", 1000, "m_bottom" },     // the picture: pause
    { "\xF0\x28\x14\x01", 1500, "m_paused" },     // the time: counting down
    { "\xF0\xEE\x05\x01", 1500, "m_count" },      // ?: the help
    { "\xF0\xFA\x05\x01", 2000, "m_help" },       // its X: closed
    { "\xF0\x80\x64\x02", 1500, "m_closed" },     // the right button: the browser
    { "\xF0\x80\x64\x02", 2000, "m_browser" },    // again: (the card: no folder above) the player
    { "\xF0\xFA\x05\x01", 2000, "m_back" },       // X: the menu (it stops)
    { "\x01", 2000, "m_menu" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=yt: YouTube from the browser; the PC's screen from the browser
static const step_t script_yt[] = {
    { "?", 2500, NULL },                        // ? T: the menu, A: the PC's address
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },                        // the player
    { "o", 3000, "y_start" },                   // the browser: the card
    { "\x1d\r", 12000, "y_card" },              // the first: the network
    { "\r", 9000, "y_sources" },               // (the cursor on YouTube)            // YouTube: the search box
    { "cats", 1500, NULL },
    { "\x08s\r", 1500, "y_typed" },             // (BS, s) Enter: the PC searches
    { "rvls", 4000, "y_results" },              // the choices: 48 KB/s, SCREEN 5, light +1, 64 kbit/s
    { "n", 1500, "y_choices" },                 // N: the next page
    { "p", 3000, "y_page2" },                   // P: back to the first
    { "\r", 3000, "y_page1" },                  // the first: the PC makes it
    { "\x01", 2500, "y_making" },
    { "\x01", 6000, "y_playing" },              // it plays (as it grows)
    { "\x01", 25000, "y_later" },
    { "o", 2000, NULL },                        // the browser: it is there, playing
    { "\x08", 2000, "y_browser" },              // BS: the network
    { "\x1f\x1f\x1f\r", 2000, "y_back" },       // the WiFi test
    { "\x01", 9000, "y_test" },
    { "\x1b", 22000, "y_tested" },              // ESC: the browser
    { "\x1e\r", 2000, "y_back2" },               // The PC's screen: the MSX's W
    { "\x1b", 4000, "y_watch" },                // (its list) ESC: the menu
    { "\x01", 1500, "y_menu" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=card: the card's folders, D, the help's pages, ESC in the player
static const step_t script_card[] = {
    { "o", 3000, NULL },                        // the browser: the card's /MOVIES
    { "\x08", 9000, "c_movies" },               // BS: up, the card's top (the cursor on MOVIES)
    { "\x1f\r", 1500, "c_top" },                // OTHER
    { "\x1f", 1500, "c_other" },                // its movie
    { "d", 1000, NULL },                        // D: the question
    { "n", 1000, "c_ask" },                     // no
    { "d", 1000, "c_no" },
    { "y", 1000, NULL },                        // yes: deleted
    { "\x08", 1500, "c_deleted" },              // BS: the top again
    { "?", 1500, "c_up" },                      // the help
    { "\x1d", 1000, "c_help1" },                // its other page
    { "\x1b", 1000, "c_help2" },                // closed
    { "\x1b", 1500, NULL },                     // ESC: the player
    { "\x1b", 1500, "c_player" },               // ESC in the player: the browser
    { "\x01", 1500, "c_back" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=usb: the USB cable (PicoAmp's test build on a pty): its movies, the speed test
static const step_t script_usb[] = {
    { "?", 2500, NULL },                        // ? T A: the PC's address (PicoAmp's test, here)
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "127.0.0.1:18779\r", 300, NULL },
    { "f", 1500, NULL },                        // the player
    { "o", 3000, NULL },                        // the browser: the card
    { "\x1d\r", 9000, "u_card" },               // the network
    { "\x1f\x1f\x1f\x1f\r", 5000, "u_net" },     // PicoAmp on the PC
    { "\x1f\r", 4000, "u_pc" },                 // its first movie
    { "\x01", 15000, "u_play" },
    { "o", 2000, NULL },
    { "\x08", 3000, "u_list" },                 // BS: the network
    { "\x1f\x1f\x1f\r", 2000, "u_back" },        // the speed test (over the cable)
    { "\x01", 26000, "u_test" },
    { "\x01", 1000, "u_tested" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=long: a long movie on the PC over the cable: far into it (past 16 MB), a long pause
static const step_t script_long[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "127.0.0.1:18779\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, NULL },
    { "\x1d\r", 9000, NULL },                  // the network
    { "\x1f\x1f\x1f\x1f\r", 5000, NULL },     // PicoAmp on the PC
    { "\x1f\r", 4000, NULL },                  // its first movie
    { "\x01", 8000, "l_play" },
    { "........", 1500, NULL },                 // + 80 s (in the player)
    { "\x01", 8000, "l_far" },
    { " ", 1000, NULL },                        // pause
    { "\x01", 40000, "l_paused" },
    { " ", 1000, NULL },                        // on again
    { "\x01", 8000, "l_after" },
    { "\x01", 8000, "l_after2" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=wifilong: the same over the WiFi, with a PC that gives up on a paused
// reader (SIM_STALL_CLOSE)
static const step_t script_wifilong[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, NULL },
    { "\x1d\r", 9000, NULL },                  // the network
    { "\x1f\x1f\x1f\r", 5000, "w_net" },     // PicoAmp on the PC
    { "\x1f\r", 4000, NULL },                  // its first movie
    { "\x01", 8000, "w_play" },
    { " ", 1000, NULL },                        // pause
    { "\x01", 30000, "w_paused" },
    { " ", 1000, NULL },                        // on again
    { "\x01", 8000, "w_after" },
    { "\x01", 8000, "w_after2" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=two: the card's first movie, then the next (pictures of both)
static const step_t script_two[] = {
    { "f", 2500, NULL },
    { "o", 3000, NULL },
    { "\r", 3000, NULL },
    { "\x01", 6000, "two_a" },
    { "n", 500, NULL },
    { "\x01", 6000, "two_b" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=title: the card's first movie (SIM_FILM_MS films it)
static const step_t script_title[] = {
    { "\x01", 9000, NULL },                     // (SIM_TITLE=1: the start's film plays, then the browser)
    { "\x01", 3000, "t_after" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=titleskip (SIM_TITLE=1): a key in the title film: on to the app at once
static const step_t script_titleskip[] = {
    { " ", 2500, "s_title" },
    { "\x01", 1500, "s_after" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=preview (SIM_NASFILM, SIM_MOVIES with History/): a YouTube preview over the
// USB cable (MAX, 128 kbit/s), G while it plays, then the PC's History: one of it plays, G
static const step_t script_preview[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, "p_card" },                     // the card: Network, History, .. , A.PTV
    { "\x1e\x1e\x1e\x1e\x1f\x1f\x1f\r", 4000, "p_cardplay" },   // A.PTV plays (into the history)
    { "o", 2000, NULL },
    { "\x1e\x1e\x1e\x1e\x1e\r", 12000, "p_sources" },        // the network
    { "\r", 3000, NULL },                       // YouTube: the search box
    { "cats\r", 4000, "p_results" },
    { "\r", 9000, "p_playing" },                // the first: a preview, it plays
    { "g", 1500, "p_parked" },                   // G: kept when it stops (nothing asked yet)
    { "\x01", 3000, NULL },
    { "s", 2500, "p_stopped" },                  // S: now the PC keeps it
    { "o", 2000, NULL },
    { "\x08\x08", 3000, NULL },                // BS BS: the card
    { "\x1e\x1e\x1e\x1e\x1e\x1e\x1f\r", 3000, "p_history" },   // its History
    { "\x1f" "d", 2000, "p_removed" },        // D on the second: out of the history
    { "\x1f\x1f\x1f\x1f\r", 1500, "p_clear_ask" },   // the last line: clear all?
    { "y", 2000, "p_cleared" },
    { "\x01", 1500, "p_after" },
    { NULL, 0, NULL },
};

// (the preview walk up to D: the history's file then)
static const step_t script_histd[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, "p_card" },                     // the card: Network, History, .. , A.PTV
    { "\x1e\x1e\x1e\x1e\x1f\x1f\x1f\r", 4000, "p_cardplay" },   // A.PTV plays (into the history)
    { "o", 2000, NULL },
    { "\x1e\x1e\x1e\x1e\x1e\r", 12000, "p_sources" },        // the network
    { "\r", 3000, NULL },                       // YouTube: the search box
    { "cats\r", 4000, "p_results" },
    { "\r", 9000, "p_playing" },                // the first: a preview, it plays
    { "g", 1500, "p_parked" },                   // G: kept when it stops (nothing asked yet)
    { "\x01", 3000, NULL },
    { "s", 2500, "p_stopped" },                  // S: now the PC keeps it
    { "o", 2000, NULL },
    { "\x08\x08", 3000, NULL },                // BS BS: the card
    { "\x1e\x1e\x1e\x1e\x1e\x1e\x1f\r", 3000, "p_history" },   // its History
    { "\x1f" "d", 2000, "p_removed" },        // D on the second: out of the history
    { "\x01", 2500, "d_after" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=favs: * on a card movie in the browser, the favourites list, 8 in the player
// (off again), the list empty, then * on a YouTube result
static const step_t script_favs[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, "f_card" },                     // the card: Network, Favourites, History, .., A.PTV
    { "\x1e\x1e\x1e\x1e\x1f\x1f\x1f\x1f", 1500, NULL },   // on A.PTV
    { "*", 1500, "f_star" },                     // a favourite: its star
    { "\x1e\x1e\x1e\x1e\x1e\x1f\r", 2500, "f_favs" },     // the favourites: A
    { "\r", 4000, "f_plays" },                   // it plays (the player)
    { "8", 1500, "f_off" },                       // 8: not a favourite any more
    { "o", 2500, "f_empty" },                     // the browser: the favourites, empty
    { "\x01", 1500, "f_after" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=help: the browser's help page
static const step_t script_help[] = {
    { "o", 3000, NULL },
    { "?", 2000, "h_help" },
    { "\x01", 1000, "h_after" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=covers: a YouTube search, C: its covers, the next, the next page, back, C,
// Enter: it plays
static const step_t script_covers[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, NULL },
    { "\x1e\x1e\x1e\x1e\x1e\r", 12000, NULL },   // the network
    { "\r", 3000, NULL },                       // YouTube: the search box
    { "cats\r", 4000, "c_results" },
    { "c", 6000, "c_covers" },                   // C: the covers (SCREEN 8)
    { "\x1c\x1f", 2000, "c_moved" },            // right, down: the 5th
    { "n", 4000, "c_page2" },                    // the next page: 10-15
    { "\x1b", 3000, "c_back" },                 // ESC: the list, on that one
    { "c", 5000, "c_again" },
    { "*", 2000, "c_fav" },                      // a favourite: its star
    { "-", 1500, "c_vol" },                      // - : the player's volume (a word at the bottom)
    { "\x01", 1000, "c_vol2" },
    { "u", 1500, "c_u" },                        // U: up next (a word at the bottom)
    { "i", 1500, "c_i" },                        // I: into which playlist?
    { "\x1b", 1500, "c_i_no" },                  // ESC: not
    { "\r", 9000, "c_plays" },                  // Enter: it plays
    { "\x01", 2000, "c_after" },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=plist: U (the queue), I (into a new playlist), the playlists, the PC's
// copied onto the card, its order changed, a line out; it plays, N: the queue's first,
// N: the playlist's next; a card's .M3U
static const step_t script_plist[] = {
    { "?", 2500, NULL },
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "10.0.0.5\r", 300, NULL },
    { "f", 1500, NULL },
    { "o", 3000, "p_card" },                     // the card: Network ... Playlists, .., A.PTV, MIX.M3U
    { "u", 1500, "p_queued" },                   // U on A.PTV: up next
    { "i", 1500, "p_pick" },                     // I: into a new one (PLAYLIST 1)?
    { "\r", 1500, "p_picked" },
    { "\x1e\x1e\r", 3000, "p_lists" },             // the playlists (and the PC's)
    { "\x1f\x1f\x1f\r", 4000, "p_import" },       // the PC's Party: onto the card, opened
    { ".", 1500, "p_moved" },                    // the first one down
    { "\x1f" "d", 1500, "p_out" },               // the third out
    { "\x1e\x1e\r", 9000, "p_plays" },             // the first plays (YouTube's: made)
    { "n", 4000, "p_next_q" },                   // N: the queue's A.PTV
    { "o", 2000, "p_br" },                       // the browser: the queue empty now?
    { "\x08\r", 2000, "p_queue" },               // back, the queue
    { "\x1b", 1000, NULL },
    { "n", 9000, "p_next_l" },                   // N: the playlist's next (YouTube's v3)
    { "o", 2000, NULL },
    { "\x08\x08", 3000, "p_card2" },          // back to the card
    { "\x1f\r", 2500, "p_m3u" },  // MIX.M3U: a card's playlist
    { "\x01", 1500, "p_m3u2" },
    { "?", 1500, NULL },
    { "\x1c\x1c", 1500, "p_help3" },
    { "\x01", 1000, "p_help3b" },
    { "\x1b", 1000, NULL },
    { NULL, 0, NULL },
};

// SIM_SCRIPT=amp (built with -DPICOTUBE_DUAL): the player's A: back to PicoAmp
static const step_t script_amp[] = {
    { "o", 2500, NULL },                        // the browser: A there too
    { "a", 300, "amp_browser" },
    { "\x01", 4000, NULL },                     // (the MSX waits in RAM, then jp 0: the run ends)
    { NULL, 0, NULL },
};
// SIM_SCRIPT=usbfetch: PicoAmp's list for the card fetched over the USB cable
static const step_t script_usbfetch[] = {
    { "?", 2500, NULL },                        // ? T A: the PC's address
    { "t", 1500, NULL },
    { "a", 500, NULL },
    { "127.0.0.1:18779\r", 300, NULL },
    { "f", 1500, NULL },                        // the player
    { "\x01", 3000, NULL },                     // (the cable first)
    { "o", 3000, NULL },                        // the browser: the card (and PicoAmp's new ones)
    { "\x01", 6000, "f_first" },
    { "f", 1000, NULL },                        // F: again
    { "\x01", 3000, "f_again" },
    { "\x01", 8000, "f_done" },
    { NULL, 0, NULL },
};
// SIM_SCRIPT=card2: a card with 40 folders at its top and a second partition
static const step_t script_card2[] = {
    { "o", 3000, NULL },                        // the browser: /MOVIES
    { "\x08", 9000, NULL },                     // BS: the card's top (the cursor on MOVIES)
    { "\x01", 1500, "p_top" },
    { "\x1e\r", 1500, NULL },                   // above: Partition 2
    { "\x01", 1500, "p_part" },
    { "\r", 1500, NULL },                       // its first: FILMS
    { "\x01", 1500, "p_films" },
    { "\x08", 1500, NULL },                     // up: the partition's top
    { "\x08", 1500, "p_ptop" },                 // up: the card's top
    { "\x1c\x1c", 1500, "p_root" },             // the last page: More
    { "\r", 1000, NULL },
    { "\x01", 1500, "p_more" },
    { NULL, 0, NULL },
};
static const step_t *script = script_full;
static int step_i, key_i;
static unsigned long step_t0;
static char textlog[65536];
static int textlen;
static const char *outdir;
static unsigned flips_at, ms_at;

static unsigned now_ms(void) { return (unsigned)(cpu.cyc / (CPU_HZ / 1000)); }

static void push16(uint16_t v) { cpu.sp -= 2; ram[cpu.sp] = (uint8_t)v; ram[cpu.sp + 1] = (uint8_t)(v >> 8); }
static uint16_t pop16(void) { uint16_t v = (uint16_t)(ram[cpu.sp] | ram[cpu.sp + 1] << 8); cpu.sp += 2; return v; }
static void ret(void) { cpu.pc = pop16(); }
static void save_png(const char *name);

// SCREEN 0 as text (the browser): CHPUT, POSIT, CLS; a shot in SCREEN 0 writes NAME.txt
static char tscr[24][81];
static int tx = 1, ty = 1, tw = 80;
static void t_clear(void) { memset(tscr, ' ', sizeof tscr); for (int y = 0; y < 24; y++) tscr[y][80] = 0; tx = ty = 1; }
static void t_put(char c)
{
    if (c == 13) { tx = 1; return; }
    if (c == 10) { if (ty < 24) ty++; else { memmove(tscr, tscr[1], sizeof tscr[0] * 23); memset(tscr[23], ' ', 80); } return; }
    if (c == 12) { t_clear(); return; }
    if (c < 32) return;
    if (tx > tw) { tx = 1; t_put(10); }
    tscr[ty - 1][tx - 1] = c;
    tx++;
}

// the mouse in port 1: "\xF0" X Y B in a step's keys moves it there (X 1-255,
// Y 1-210), then clicks button B (1 left, 2 right; 3: none)
static int ms_x = 128, ms_y = 100, ms_tx = -1, ms_ty, ms_btn, ms_dx, ms_dy, ms_press, ms_release;
static int key_take(void);
static int key_ready(void)
{
    const step_t *s = &script[step_i];
    if (!s->keys) return 0;
    if ((unsigned char)s->keys[key_i] == 0xF0 && (key_i > 0 || now_ms() - step_t0 >= s->delay_ms))
    {
        if (ms_tx >= 0) return 0;               // (the last one still going)
        key_take();                             // (its shot)
        ms_tx = (unsigned char)s->keys[key_i];
        ms_ty = (unsigned char)s->keys[key_i + 1];
        ms_btn = (unsigned char)s->keys[key_i + 2];
        key_i += 3;
        if (!s->keys[key_i]) { step_i++; key_i = 0; step_t0 = now_ms(); }
        return 0;
    }
    if (key_i > 0) return 1;                    // the rest of a typed text
    return now_ms() - step_t0 >= s->delay_ms;
}
static int key_take(void)
{
    const step_t *s = &script[step_i];
    if (key_i == 0 && s->shot)
    {
        save_png(s->shot);
        unsigned f = vdp.flips - flips_at, dt = now_ms() - ms_at;
        printf("[%6u ms] %-11s %u pages shown in %u ms = %.1f fps, bytes copied %u%%, copy %u us, lost %u", now_ms(), s->shot, f, dt,
               dt ? f * 1000.0 / dt : 0, pcview_copied_pct(), (unsigned)pt_copy_us(), (unsigned)pt_lost());
        if (sync_n) printf(", picture %+d ms after its sound", (int)(sync_sum / (int64_t)sync_n));
        printf("\n");
        sync_sum = 0;
        sync_n = 0;
    }
    if (key_i == 0) { flips_at = vdp.flips; ms_at = now_ms(); }
    int k = (unsigned char)s->keys[key_i++];
    if (!s->keys[key_i]) { step_i++; key_i = 0; step_t0 = now_ms(); }
    return k;
}

static z80 isr_saved;

static int bios(void)
{
    switch (cpu.pc)
    {
    case 0x0038:                        // frame interrupt: JIFFY, then H.TIMI
    {
        isr_saved = cpu;                // (the BIOS keeps every register)
        uint16_t j = (uint16_t)(ram[0xFC9E] | ram[0xFC9F] << 8) + 1;
        ram[0xFC9E] = (uint8_t)j; ram[0xFC9F] = (uint8_t)(j >> 8);
        cpu.cyc += 300;
        push16(0x0039);
        cpu.a = vdp_in(0x99);
        cpu.pc = 0xFD9F;
        return 1;
    }
    case 0x0039:                        // (the end of the interrupt)
    {
        unsigned long cyc = cpu.cyc;
        uint16_t sp = cpu.sp;
        cpu = isr_saved;
        cpu.cyc = cyc;
        cpu.sp = sp;
        cpu.iff1 = cpu.iff2 = 1;
        ret(); return 1;
    }
    case 0x0024:                        // ENASLT
        if ((cpu.h & 0xC0) == 0x80) page2_cart = cpu.a == 1;
        ret(); return 1;
    case 0x0047:                        // WRTVDP
        vdp.reg[cpu.c & 63] = cpu.b;
        if (cpu.c == 1) ram[0xF3E0] = cpu.b;
        if (cpu.c == 8) ram[0xFFE7] = cpu.b;
        if (cpu.c == 9) ram[0xFFE8] = cpu.b;
        cpu.cyc += 100;
        ret(); return 1;
    case 0x005F:                        // CHGMOD
        vdp.screen = cpu.a;
        {   // the sprite tables as the BIOS puts them (PATBAS, ATRBAS)
            uint16_t pb = cpu.a == 5 || cpu.a == 6 ? 0x7800 : cpu.a >= 7 ? 0xF000 : 0x3800, ab = cpu.a == 5 || cpu.a == 6 ? 0x7600 : cpu.a >= 7 ? 0xFA00 : 0x1B00;
            ram[0xF926] = (uint8_t)pb; ram[0xF927] = (uint8_t)(pb >> 8); ram[0xF928] = (uint8_t)ab; ram[0xF929] = (uint8_t)(ab >> 8);
        }
        vdp.reg[2] = 0x1F;
        vdp.reg[1] = 0x60;
        ram[0xF3E0] = 0x60;
        memset(vdp.vram, 0, cpu.a == 5 ? 32768 : cpu.a == 7 ? 131072 : cpu.a == 8 ? 65536 : 16384);
        if (cpu.a == 0) { textlen += snprintf(textlog + textlen, sizeof textlog - textlen, "\n----- SCREEN 0 -----\n"); tw = ram[0xF3AE] ? ram[0xF3AE] : 40; t_clear(); }
        cpu.cyc += 50000;
        cpu.iff1 = cpu.iff2 = 1;
        ret(); return 1;
    case 0x0062: case 0x006C: case 0x0156: case 0x00C0:
        ret(); return 1;
    case 0x00DB:                        // GTPAD: the mouse in port 1 (port 2: nothing)
        if (cpu.a == 12)
        {
            ms_dx = ms_dy = 0;
            if (ms_tx >= 0)
            {
                int dx = ms_tx - ms_x, dy = ms_ty - ms_y;
                ms_dx = dx > 40 ? 40 : dx < -40 ? -40 : dx;
                ms_dy = dy > 40 ? 40 : dy < -40 ? -40 : dy;
                ms_x += ms_dx; ms_y += ms_dy;
                if (!ms_dx && !ms_dy) { if (ms_btn == 1 || ms_btn == 2) ms_press = ms_btn; ms_tx = -1; }
            }
            cpu.a = 0;
        }
        else if (cpu.a == 13) cpu.a = (uint8_t)ms_dx;
        else if (cpu.a == 14) cpu.a = (uint8_t)ms_dy;
        else cpu.a = 0xFF;
        cpu.cyc += 2000;
        ret(); return 1;
    case 0x00D8:                        // GTTRIG: its buttons (pressed for one read)
        if (cpu.a == 1) { if (ms_release) { ms_press = 0; ms_release = 0; } cpu.a = ms_press == 1 ? 0xFF : 0; }
        else if (cpu.a == 3) { cpu.a = ms_press == 2 ? 0xFF : 0; if (ms_press) ms_release = 1; }
        else cpu.a = 0;
        cpu.cyc += 200;
        ret(); return 1;
    case 0x009C:                        // CHSNS
        cpu.zf = !key_ready();
        cpu.cyc += 60;
        ret(); return 1;
    case 0x009F:                        // CHGET
        cpu.iff1 = cpu.iff2 = 1;
        if (!key_ready()) { cpu.cyc += 500; return 1; }
        cpu.a = (uint8_t)key_take();
        ret(); return 1;
    case 0x00C6:                        // POSIT
        tx = cpu.h; ty = cpu.l;
        ret(); return 1;
    case 0x00C3:                        // CLS
        t_clear();
        ret(); return 1;
    case 0x00A2:                        // CHPUT
        t_put((char)cpu.a);
        if (textlen < (int)sizeof textlog - 1 && cpu.a != 8) textlog[textlen++] = cpu.a == 13 ? '^' : (char)cpu.a;
        cpu.cyc += 200;
        ret(); return 1;
    case 0x0138:                        // RSLREG: the cartridge is in slot 1
        cpu.a = 0x04;
        ret(); return 1;
    default:
        if (cpu.pc < 0x4000) { fprintf(stderr, "BIOS call %04X not modelled\n", cpu.pc); exit(1); }
        return 0;
    }
}

// ---------------- picture ----------------
static void draw_pointer(const char *path)
{
    // the mouse pointer (sprites 0 and 1, 8 x 8) onto the picture
    uint16_t ab = (uint16_t)(ram[0xF928] | ram[0xF929] << 8), pb = (uint16_t)(ram[0xF926] | ram[0xF927] << 8);
    if (vdp.screen < 5 || (vdp.reg[8] & 2)) return;
    int y = vdp.vram[ab], x = vdp.vram[ab + 1];
    if (y == 216) return;
    y = (y + 1) & 255;
    FILE *f = fopen(path, "r+b");
    if (!f) return;
    int w = vdp.screen == 7 ? 512 : 256, sx = vdp.screen == 7 ? 2 : 1, hdr = vdp.screen == 7 ? 15 : 15;
    for (int sp = 1; sp >= 0; sp--)
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                if (vdp.vram[pb + sp * 8 + r] & (0x80 >> c))
                    for (int k = 0; k < sx; k++)
                    {
                        int px = (x + c) * sx + k, py = y + r;
                        if (px >= w || py >= 212) continue;
                        fseek(f, hdr + (py * w + px) * 3, SEEK_SET);
                        uint8_t v = sp ? 0 : 255;
                        fputc(v, f); fputc(v, f); fputc(v, f);
                    }
    fclose(f);
}

static void save_png(const char *name)
{
    if (vdp.screen == 0)
    {
        char p[512];
        snprintf(p, sizeof p, "%s/%s.txt", outdir, name);
        FILE *f = fopen(p, "w");
        for (int y = 0; y < 24 && f; y++)
        {
            int e = tw;
            while (e > 0 && tscr[y][e - 1] == ' ') e--;
            fprintf(f, "%.*s\n", e, tscr[y]);
        }
        if (f) fclose(f);
        return;
    }
    if (getenv("SIMDBG"))
    {
        extern void pclink_debug(void);
        extern unsigned pcview_dbg_runs, pcview_dbg_sent, pcview_dbg_rows;
        pclink_debug();
        printf("    page 0's last runs: %u runs, %u bytes, %u rows\n", pcview_dbg_runs, pcview_dbg_sent, pcview_dbg_rows);
        {
            int sl = pt_status[ST_TAKEN_SLOT];
            if (sl < 3)
            {
                uint8_t *t = pt_buf + sl * PT_SLOT_SIZE + PT_TAB_OFFSET;
                printf("    taken slot %d: %d rects, flags %02X:", sl, t[0], t[1]);
                for (int i = 0; i < t[0]; i++) { printf(" ["); for (int k = 0; k < 8; k++) printf("%02X", t[2 + i * 8 + k]); printf("]"); }
                printf("\n");
            }
        }
        if (vdp.screen == 8)
            for (int pg = 0; pg < 2; pg++)
            {
                printf("    S8 page %d rows 20..170 (first..last row with bytes, and at x=64..191 row 50, 120):", pg);
                int f = -1, l = -1;
                for (int y = 20; y < 170; y++) { int nz = 0; for (int x = 0; x < 256; x++) nz |= vdp.vram[pg * 65536 + y * 256 + x]; if (nz) { if (f < 0) f = y; l = y; } }
                printf(" %d..%d  %02X %02X\n", f, l, vdp.vram[pg * 65536 + 50 * 256 + 70], vdp.vram[pg * 65536 + 120 * 256 + 70]);
            }
        printf("  [%s] R#2=%02X DPAGE=%d PPAGE=%02X TPAGE=%d NPAGES=%d PALON=%d vdp.pal:", name, vdp.reg[2], ram[0xC003], ram[0xC019], ram[0xC01A], ram[0xC01B], ram[0xC01C]);
        for (int i = 0; i < 16; i++) printf(" %02X%02X", vdp.pal[i][0], vdp.pal[i][1]);
        printf("\n");
        for (int pg = 0; pg < 3; pg++)
        {
            printf("    PALB[%d]:", pg);
            for (int i = 0; i < 8; i++) printf(" %02X%02X", ram[0xC0C4 + pg * 32 + i * 2], ram[0xC0C4 + pg * 32 + i * 2 + 1]);
            printf("   vram rows 4,60,140:");
            for (int y = 4; y < 150; y += 68) printf(" %02X%02X%02X", vdp.vram[pg * 32768 + y * 128 + 40], vdp.vram[pg * 32768 + y * 128 + 64], vdp.vram[pg * 32768 + y * 128 + 2]);
            printf("\n");
        }
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int page = (vdp.reg[2] >> 5) & 3;
    if (vdp.screen == 7)
    {
        // 512 x 212, 4 bits a pixel, the palette
        fprintf(f, "P6\n512 212\n255\n");
        for (int y = 0; y < 212; y++)
            for (int x = 0; x < 512; x++)
            {
                uint8_t v = vdp.vram[(page & 1) * 65536 + y * 256 + x / 2];
                int c = (x & 1) ? v & 15 : v >> 4;
                fputc(((vdp.pal[c][0] >> 4) & 7) * 255 / 7, f);
                fputc((vdp.pal[c][1] & 7) * 255 / 7, f);
                fputc((vdp.pal[c][0] & 7) * 255 / 7, f);
            }
        fclose(f);
        draw_pointer(path);
        return;
    }
    fprintf(f, "P6\n256 212\n255\n");
    for (int y = 0; y < 212; y++)
        for (int x = 0; x < 256; x++)
        {
            uint8_t r = 0, g = 0, b = 0;
            if (vdp.screen == 5)
            {
                uint8_t v = vdp.vram[page * 32768 + y * 128 + x / 2];
                int c = (x & 1) ? v & 15 : v >> 4;
                r = (uint8_t)(((vdp.pal[c][0] >> 4) & 7) * 255 / 7);
                b = (uint8_t)((vdp.pal[c][0] & 7) * 255 / 7);
                g = (uint8_t)((vdp.pal[c][1] & 7) * 255 / 7);
            }
            else if (vdp.screen == 8)
            {
                uint8_t v = vdp.vram[(page & 1) * 65536 + y * 256 + x];
                g = (uint8_t)((v >> 5) * 255 / 7);
                r = (uint8_t)(((v >> 2) & 7) * 255 / 7);
                b = (uint8_t)((v & 3) * 255 / 3);
            }
            fputc(r, f); fputc(g, f); fputc(b, f);
        }
    fclose(f);
    draw_pointer(path);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "sim ROM outdir [frames.rgb (128 x 72)]\n"); return 1; }
    outdir = argv[2];
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "end")) script = script_end;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "end2")) script = script_end2;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "big")) script = script_big;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "plist")) script = script_plist;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "mouse")) script = script_mouse;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "yt")) script = script_yt;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "card")) script = script_card;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "usb")) script = script_usb;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "usbfetch")) script = script_usbfetch;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "card2")) script = script_card2;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "long")) script = script_long;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "two")) script = script_two;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "title")) script = script_title;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "titleskip")) script = script_titleskip;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "amp")) script = script_amp;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "preview")) script = script_preview;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "histd")) script = script_histd;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "favs")) script = script_favs;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "help")) script = script_help;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "pcsort")) script = script_pcsort;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "anew")) script = script_anew;
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "covers")) script = script_covers;
    if (!getenv("SIM_TITLE")) movie_no_title();     // (SIM_TITLE=1: the start's title film too)
    if (getenv("SIM_SCRIPT") && !strcmp(getenv("SIM_SCRIPT"), "wifilong")) script = script_wifilong;
    if (argc >= 4) rgb_file = fopen(argv[3], "rb");
    static uint8_t rom[16384];
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(rom, 1, sizeof rom, f) != sizeof rom) { fprintf(stderr, "ROM?\n"); return 1; }
    fclose(f);

    fesp_host_t pc = { "pc", 5, 8765, false, false, pc_serve, pc_tick, pc_gone };
    fesp_add_host(&pc);
    fesp_host_t nas = { "nas", 7, 8200, false, false, nas_serve, pc_tick, pc_gone };
    fesp_add_host(&nas);
    fesp_udp_answer = ssdp;
    pt_init(rom);
    app_init();

    memset(ram, 0, sizeof ram);
    ram[0xFAF8] = 1;                    // EXBRSA: an MSX2
    ram[0xFFE8] = 0x02;                 // RG9SAV: PAL
    ram[0xFFE7] = 0x08;
    memset(ram + 0xFD9A, 0xC9, 0x200);  // the hooks: RET
    {
        // the BIOS's font (CGTABL at 0004h): a stand-in, font8x8 turned (bit 7 at the left)
        extern char font8x8_basic[128][8];
        ram[4] = 0xBF; ram[5] = 0x1B;
        for (int c = 0; c < 256; c++)
            for (int r = 0; r < 8; r++)
            {
                uint8_t b = (uint8_t)font8x8_basic[c & 127][r], o = 0;
                for (int i = 0; i < 8; i++) if ((b >> i) & 1) o |= (uint8_t)(0x80 >> i);
                ram[0x1BBF + c * 8 + r] = o;
            }
    }

    z80_init(&cpu);
    cpu.read_byte = rd;
    cpu.write_byte = wr;
    cpu.port_in = pin;
    cpu.port_out = pout;
    cpu.interrupt_mode = 1;
    cpu.sp = 0xF380;
    push16(0x0000);
    cpu.pc = (uint16_t)(rom[2] | rom[3] << 8);
    next_int = FRAME_T;

    unsigned long next_ms = 0;
    unsigned last_ms = 0;
    while (script[step_i].keys || now_ms() - step_t0 < script[step_i].delay_ms)
    {
        if (cpu.cyc >= next_int)
        {
            next_int += FRAME_T;
            vdp.frame_flag = 1;
            if (vdp.reg[1] & 0x20) z80_gen_int(&cpu, 0xFF);
        }
        if (cpu.cyc >= next_ms)                 // core 1 and the ESP, every ms
        {
            next_ms = cpu.cyc + CPU_HZ / 1000;
            unsigned t = now_ms();
            if (t != last_ms)
            {
                last_ms = t; fesp_tick(t); usb_sim_pace(t);
                // (SIM_FILM_MS: a picture of the screen every so many ms, from SIM_FILM_FROM on)
                static unsigned film_ms = 0, film_next = 0, film_n = 0;
                if (!film_ms && getenv("SIM_FILM_MS")) { film_ms = (unsigned)atoi(getenv("SIM_FILM_MS")); film_next = getenv("SIM_FILM_FROM") ? (unsigned)atoi(getenv("SIM_FILM_FROM")) : 0; }
                if (film_ms && t >= film_next) { char nm[32]; snprintf(nm, sizeof nm, "film_%05u", film_n++); save_png(nm); film_next += film_ms; }
            }
            app_poll(t);
        }
        if (cpu.int_pending && cpu.iff1 && !cpu.iff_delay)
        {
            cpu.int_pending = 0; cpu.halted = 0; cpu.iff1 = cpu.iff2 = 0;
            cpu.cyc += 14;
            push16(cpu.pc);
            cpu.pc = 0x38;
        }
        if (cpu.pc == 0)
        {
            printf("[%6u ms] the MSX resets (jp 0)%s; the cartridge %s\n", now_ms(), cpu.iff1 ? "" : " with the interrupts off",
                   amp_restart_ms < 0 ? "did not restart" : (int)now_ms() > amp_restart_ms + 500 ? "restarted well before" : "restarted too late");
            break;
        }
        if (bios()) continue;
        if (cpu.halted) { cpu.cyc = next_int < next_ms ? next_int : next_ms; continue; }
        z80_step(&cpu);
        cpu.cyc += 1;                   // M1 wait
        if (cpu.cyc > (unsigned long)CPU_HZ * 300) { fprintf(stderr, "timeout\n"); break; }
    }
    textlog[textlen] = 0;
    printf("%s\n", textlog);
    printf("the PC made %u pictures, %u bytes (%.1f KB/s over the run); the keys it got: %s\n",
           pc_pictures, pc_bytes, pc_bytes / 1024.0 / (now_ms() / 1000.0), cmd_log);
    printf("VDP fills: %u\n", vdp.fills);
    printf("the check: %u copies, %u with wrong bytes (%u bytes); the bytes copied lately: %u%%\n",
           checked, wrong_frames, wrong_bytes, pcview_copied_pct());
    printf("the link: %s (%u switches)\n", link_usb() ? "USB" : "the UART (WiFi)", link_switches);
    usb_sim_end();
    return 0;
}
