// PicoTube - movie.c - movies from the microSD card and from the network
//
// A movie (NAME.PTV, tools/ptvwrite.h): "PTV1", then packets [type][length:
// 2][bytes]: 'M' first (the screen, the box, the length, the title; version 2
// says whether the sound is inside), the pictures, palettes and text of
// PicoAmp's stream (vstream.h: 'F', 'P', 'I'), the sound ('A' [ms][MP3
// frames], 600 ms ahead of the pictures of its time), and at the end 'K' (the
// key pictures: their time and where to start reading for them) and 'Z' (where
// the 'K' is: the file's last 7 bytes). A version 1 movie (0.7, 0.8) has its
// sound beside it (NAME.MP3 or NAME.WAV) and no 'K'.
//
// Where they come from: the card (/MOVIES, /PICOTUBE or the root), or the
// network (netsrc.c: PicoAmp for Windows' movie folder, a media server; the
// folders by media.c), read as they come.
//
// The pictures follow the sound's clock: each is decoded when its time has
// come and the newest goes to the MSX. A seek goes to the key picture before
// the time (by 'K'; a version 1 movie on the card: found by the packets'
// heads, and the pictures from there up to the time decoded).
//
// The list for the MSX (the text bank, keys 1-9 A-Z): the card's movies, then
// the network: its sources, a source's folders and movies. Opening a folder
// gives a list again (ST_KIND 1), a movie plays (ST_KIND 2).
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include "ff.h"
#include "movie.h"
#include "fetch.h"
#include "media.h"
#include "yt.h"
#include "wifitest.h"
#include "net/link.h"
#include "netsrc.h"
#include "pclink.h"
#include "pcview.h"
#include "proto.h"
#include "sound.h"
#include "vstream.h"
#include "ui.h"
#include "pva/pva_internal.h"

#define MAX_ENT     35
#include "shared.h"
#define PKT_MAX     SHARE_PKT_MAX
#define KEYS        512             // (a longer movie's: every 2nd, 3rd ... kept; RAM is short)
#define PER_POLL    10              // packets at most a call (the sound needs its turn)

uint32_t plat_ms(void);

static FATFS fs;
static bool mounted;

// ---- the list
typedef struct
{
    char name[64]; char kind; uint32_t size, ms; char ref[168];
    uint8_t scr, bw, bh;                // how it was made (its 'M' and 'N'), 0: not known
    uint16_t snd, lim, avg;             // the sound's kbit/s, the limit's KB/s, KB/s on average
    bool note;
} ent_t;
// kind: 'm' a movie on the card (ref: its path), 'N' the network, 's' a source,
// 'd' a folder (ref: its id / name), 'n' a movie on the network (ref: its address), 'u' back
static ent_t ents[MAX_ENT];
static int n_ent;
enum { LV_CARD, LV_SOURCES, LV_FOLDER, LV_YT };
static int level;
static bool waiting;                // media.c works on a list
static unsigned list_gen;           // + 1 each new list
static char path_txt[80];           // the list's title: where it is

// ---- the player
static bool player;                 // a movie was chosen (playing, paused or stopped)
static int play_i = -1;             // its entry
static unsigned play_gen;           //   in that list
static char play_name[64];          //   its name (found again when its list comes back)
static bool shf, rep, mute, countdown, dark;
static uint8_t viz_mode, bg_i, eq_i;
static uint32_t rnd = 12345;
static const uint8_t bgs[] = { 0x01, 0x00, 0x25, 0x24, 0x20, 0x08 };    // navy (PicoAmp's), black, blue, grey, green, red
static const int8_t eq_tab[8][5] = { { 0, 0, 0, 0, 0 }, { 5, 2, -2, 3, 5 }, { -1, 3, 4, 2, -1 }, { 3, 1, -1, 2, 4 },
                                     { 3, 0, -1, 1, 3 }, { -4, -1, 4, 3, -2 }, { 8, 4, 0, 0, 0 }, { 6, 2, 0, 1, 5 } };
static const char *const eq_names[8] = { "FLAT", "ROCK", "POP", "JAZZ", "CLASS", "VOICE", "BASS", "LOUD" };

// ---- the movie
static FIL f;

static bool is_net;
// the start's title film (title_ptv.c, in flash): played from memory like a card's movie
extern const uint8_t title_ptv[];
extern const uint32_t title_ptv_size;
static bool is_mem, title_on, title_done, title_wait;
static uint32_t title_t0;               // (the start: the screen comes first, then the film)
static uint32_t mem_at;

// the movie's file: the card's (f) or the title film in flash
static FRESULT mv_read(void *b, UINT n, UINT *br)
{
    if (!is_mem) return f_read(&f, b, n, br);
    uint32_t k = mem_at < title_ptv_size ? title_ptv_size - mem_at : 0;
    if (k > n) k = n;
    memcpy(b, title_ptv + mem_at, k);
    mem_at += k;
    *br = (UINT)k;
    return FR_OK;
}
static FRESULT mv_seek(uint32_t at)
{
    if (!is_mem) return f_lseek(&f, at);
    mem_at = at < title_ptv_size ? at : title_ptv_size;
    return FR_OK;
}
static uint32_t mv_tell(void) { return is_mem ? mem_at : (uint32_t)f_tell(&f); }
static uint32_t mv_size(void) { return is_mem ? title_ptv_size : (uint32_t)f_size(&f); }
static void mv_close(void) { if (is_mem) is_mem = false; else f_close(&f); }
static char net_url[320];
static bool open_, eof, paused, have_snd, snd_inside, snd_opened, ended, starting;
static int open_step;               // the network: 1 its end (where 'K' is), 2 'K', 3 the start
static uint32_t k_at;
static char title[64];
static int screen = 8, box_w = 128, box_h = 106, version;
static uint32_t total_ms, clk_t0, clk_paused, drop_before;
static bool dropping;
#define dec share_dec               // (shared.h: the PC's stream does not run meanwhile)
static bool have_pic, new_pic;
#define pk share_pk
static uint8_t pend_pal[32];
static uint8_t pend_type;
static size_t pend_len;
static bool pend, pal_due;
static uint32_t pend_pos;
static int volume = 80;
static uint32_t key_pos[KEYS], key_ms[KEYS];
static int keys;

// a key picture noted while reading (no index yet); full: every other one goes, so
// the whole movie stays seekable, a little coarser
static void note_key(uint32_t pos, uint32_t ms)
{
    if (keys && ms <= key_ms[keys - 1]) return;
    if (keys == KEYS)
    {
        for (int i = 0; i < KEYS / 2; i++) { key_pos[i] = key_pos[2 * i]; key_ms[i] = key_ms[2 * i]; }
        keys = KEYS / 2;
        if (ms - key_ms[keys - 1] < key_ms[keys - 1] - (keys > 1 ? key_ms[keys - 2] : 0)) return;   // (as far apart as the rest)
    }
    key_pos[keys] = pos;
    key_ms[keys] = ms;
    keys++;
}
static bool indexed;                // the keys came from 'K'
static uint32_t pics, pics_t0, pics_n0;
static unsigned in_fps10;

bool movie_active(void) { return player; }

void movie_no_title(void) { title_done = true; }   // (the simulator's scripts: straight to the player)      // (stopped, it still shows its screen)
static void play_entry(int i);

// ---- the browser (drawn by the cartridge, SCREEN 7)
static int play_vol = -1;
static char play_path[168];             // (the card's movie that plays: PicoAmp may not delete it)              // the playing card movie's partition (0-3)
static uint32_t play_sw;
static uint32_t reopen_pos;             // a stream that ended too soon: opened again from there
static int reopen_n;
static int32_t clock_ms(void);                // the network's changes when it started (link.c)
static char play_kind;                  // the playing movie's: 'm' the card, 'n' the network
static bool browsing, helping, to_menu;      // the browser, the help page (both SCREEN 7), back to the MSX's menu
static bool to_watch;                   // the browser's "The PC's screen": the MSX's W
static bool testing;                    // the WiFi test's page (SCREEN 7)

// Something that wants all the time there is: a movie that plays (its pictures, its
// sound), one that starts, a list or a fetch under way, the network busy. Else core 1
// rests between its rounds (app_poll), as PicoAmp's does
bool movie_busy(void)
{
    return (open_ && !paused) || starting || waiting || title_wait || testing ||
           fetch_busy() || yt_busy() || !esp_quiet() || link_owns();
}
static char seen_name[64];              // the last movie the cursor was on: what it needs
static uint32_t seen_size, seen_ms;
static ent_t seen;                      // (all of it: how it was made)
// YouTube: PicoTube's choices for the movies the PC makes (R V L S in its list), the page
static int yo_rate, yo_mode, yo_light, yo_snd, yt_page = 1;
static const int yo_rates[4] = { 64, 48, 32, 0 }, yo_snds[3] = { 96, 64, 128 };   // (0: MAX, no limit)
static bool yo_rate_set;                // (R pressed: else MAX over the USB cable, 64 over the WiFi)
static const char *const yo_modes[3] = { "s8", "s5", "s5l" }, *const yo_mnames[3] = { "SCREEN 8", "SCREEN 5", "SCREEN 5 LARGE" };
// D: the entry to delete once Y says so (-1: none); the PC's answer awaited
static int del_i = -1;
static bool del_wait;
static char del_name[64];
static int help_page;
// YouTube (yt.c): the search typed in the browser, the movie the PC makes
static bool editing, yt_wait, making;
static char edit[61], make_id[24], make_name[64];
static uint32_t make_poll;
enum { MK_GET, MK_WAIT, MK_ASK };
static int make_st;
static int cur, top;
static char status[BR_COLS + 1];        // its line above the keys: news, or why something failed
static bool status_bad;
#define BR_LIST 22                      // entries on its screen
#define BOX_Q 79                        // the title bar's ? box: columns 79-81, the X box 82-84

static void fail(const char *why)
{
    pt_status_str(ST_MSG, why, 32);
    pt_status[ST_NET] = NET_FAILED;
    snprintf(status, sizeof status, "%s", why);
    status_bad = true;
    new_pic = true;
}

// the browser's status line (fetch.c's progress comes through ST_MSG)
static void news(const char *m)
{
    snprintf(status, sizeof status, "%s", m);
    status_bad = false;
    new_pic = true;
}

static bool mount(void)
{
    if (mounted) return true;
    mounted = f_mount(&fs, "0:", 1) == FR_OK;
    return mounted;
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// ---------------------------------------------------------------- the list
static bool add_ent(const char *name, const char *ref, char kind, uint32_t size, uint32_t ms)
{
    if (n_ent >= MAX_ENT) return false;
    ent_t *e = &ents[n_ent++];
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->ref, sizeof e->ref, "%s", ref);
    e->kind = kind;
    e->size = size;
    e->ms = ms;
    return true;
}

// PicoAmp's list: how the movie just added was made
static void made_info(int screen, int bw, int bh, unsigned snd, unsigned lim, unsigned avg)
{
    if (!n_ent) return;
    ent_t *e = &ents[n_ent - 1];
    if (e->kind != 'n') return;
    e->scr = (uint8_t)screen; e->bw = (uint8_t)bw; e->bh = (uint8_t)bh;
    e->snd = (uint16_t)snd; e->lim = (uint16_t)lim; e->avg = (uint16_t)avg;
    e->note = snd || lim || avg;
}

static void hms(char *o, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000u;
    if (s >= 3600u) snprintf(o, n, "%u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u), (unsigned)(s % 60u));
    else snprintf(o, n, "%02u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
}

// the list's ".." (the first, or after the card's network entry), -1: none
static int up_index(void)
{
    for (int i = 0; i < n_ent && i < 2; i++) if (ents[i].kind == 'u') return i;
    return -1;
}

static int list_first = -1;            // the cursor's first place (the card: its folder's first)
static void publish(void)
{
    list_gen++;
    // the cursor: on the movie that plays, if it is in this list (next and
    // previous go on through it then)
    cur = 0;
    for (int i = 0; i < n_ent && player; i++)
        if ((ents[i].kind == 'm' || ents[i].kind == 'n') && !strcmp(ents[i].name, play_name)) { cur = i; play_i = i; play_gen = list_gen; break; }
    if (cur == 0 && n_ent > 1 && ents[0].kind == 'u') cur = 1;      // (the first in it, not "..")
    if (cur == 0 && list_first > 0 && list_first < n_ent) cur = list_first;
    list_first = -1;
    top = cur / BR_LIST * BR_LIST;
    status[0] = 0;
    pt_status[ST_COUNT] = (uint8_t)n_ent;
    pt_status[ST_KIND] = KIND_LIST;
    pt_status[ST_NET] = NET_DONE;
    new_pic = true;
}

// a movie's length from its 'M' (the card)
// a movie's header: its length from 'M', how it was made from 'N' (into e)
static uint32_t card_ms_info(const char *path, ent_t *e)
{
    FIL g;
    static uint8_t h[4 + 3 + 80 + 3 + 8];
    UINT br = 0;
    uint32_t ms = 0;
    if (f_open(&g, path, FA_READ) != FR_OK) return 0;
    if (f_read(&g, h, sizeof h, &br) == FR_OK && br >= 4 + 3 + 15 && !memcmp(h, "PTV1", 4) && h[4] == 'M')
    {
        unsigned ml = (unsigned)h[5] | (unsigned)h[6] << 8;
        ms = le32(h + 7 + 6);
        if (e)
        {
            e->scr = h[8]; e->bw = h[9]; e->bh = h[10];
            const uint8_t *q = h + 7 + ml;
            if (7 + ml + 11 <= br && q[0] == 'N' && q[1] >= 8 && q[3] == 1)
            {
                e->note = true;
                e->snd = (uint16_t)(q[4] | q[5] << 8);
                e->lim = (uint16_t)(q[6] | q[7] << 8);
                e->avg = (uint16_t)(q[8] | q[9] << 8);
            }
        }
    }
    f_close(&g);
    return ms;
}

static int by_name(const void *a, const void *b)
{
    // (the card's folders first)
    const ent_t *x = a, *y = b;
    if ((x->kind == 'c') != (y->kind == 'c')) return x->kind == 'c' ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

// the card: card_dir's folders ('c') and movies (.PTV); the first time /MOVIES
// (or /PICOTUBE) when there is one, else the top; ".." up to the card's top
static char card_dir[168];
static int card_page;                   // (a big folder: 25 at a time, in the card's order)
#define CARD_PAGE (MAX_ENT - 10)          // (the network, "..", 3 partitions, 2 pinned, 2 pages, room)

// the card's other partitions (volumes 1-3: its MBR's partitions 2-4), one mounted
// at a time (fsx)
#if defined(FF_MULTI_PARTITION) && FF_MULTI_PARTITION
PARTITION VolToPart[FF_VOLUMES] = { { 0, 0 }, { 0, 2 }, { 0, 3 }, { 0, 4 } };
#endif
static FATFS fsx;
static int fsx_vol = -1;
static bool mount_vol(int v)
{
    if (v == 0) return mount();
    if (fsx_vol == v) return true;
    char d[3] = { (char)('0' + v), ':', 0 };
    if (fsx_vol > 0)
    {
        if (open_ && !is_net && play_name[0] && play_vol == fsx_vol) return false;   // (a movie of it plays)
        char o[3] = { (char)('0' + fsx_vol), ':', 0 };
        f_mount(NULL, o, 0);
        fsx_vol = -1;
    }
    if (f_mount(&fsx, d, 1) != FR_OK) return false;
    fsx_vol = v;
    return true;
}

static bool skip_dir(const FILINFO *fi)
{
    return fi->fname[0] == '.' || (fi->fattrib & AM_SYS) || !strcasecmp(fi->fname, "System Volume Information") ||
           !strcasecmp(fi->fname, "$RECYCLE.BIN");
}

// the card: the network first, then ".." (up), the card's other partitions, then
// card_dir's folders ('c', /MOVIES and /PICOTUBE first at its top) and movies (.PTV);
// the first time /MOVIES (or /PICOTUBE) when there is one, else the top. A big
// folder a page at a time ("More", "Previous ones")
static void list_card(void)
{
    level = LV_CARD;
    n_ent = 0;
    add_ent("Network: PicoAmp on the PC, YouTube, media servers", "", 'N', 0, 0);
    if (mount())
    {
        DIR dd;
        static FILINFO fi;
        if (!card_dir[0])
        {
            static const char *const dirs[] = { "0:/MOVIES", "0:/PICOTUBE" };
            snprintf(card_dir, sizeof card_dir, "0:");
            for (int d = 0; d < 2; d++)
                if (f_opendir(&dd, dirs[d]) == FR_OK) { f_closedir(&dd); snprintf(card_dir, sizeof card_dir, "%s", dirs[d]); break; }
        }
        int vol = card_dir[0] - '0';
        if (vol < 0 || vol > 3 || !mount_vol(vol)) { snprintf(card_dir, sizeof card_dir, "0:"); vol = 0; card_page = 0; }
        bool root = !strcmp(card_dir, "0:");
        if (!root) add_ent("..", "", 'u', 0, 0);
        // the other partitions (with their labels), when the card has any
        static int8_t parts = -1;                                   // (found once: 0-3 more)
        if (parts < 0)
        {
            parts = 0;
            for (int v = 1; v <= 3; v++) { if (mount_vol(v)) parts = (int8_t)v; }
            if (vol) mount_vol(vol);
        }
        for (int v = 0; v <= parts; v++)
        {
            if (v == vol) continue;
            char d[3] = { (char)('0' + v), ':', 0 }, lb[24] = "", nm[64];
            if (v && !mount_vol(v)) continue;
            f_getlabel(d, lb, NULL);
            snprintf(nm, sizeof nm, "Partition %d%s%s", v + 1, lb[0] ? ": " : "", lb);
            add_ent(nm, d, 'c', 0, 0);
        }
        if (parts > 0 && vol) mount_vol(vol);
        int first = n_ent;
        if (root && card_page == 0)
        {
            static const char *const pin[] = { "MOVIES", "PICOTUBE" };
            for (int d = 0; d < 2; d++)
            {
                char path[24];
                snprintf(path, sizeof path, "0:/%s", pin[d]);
                if (f_opendir(&dd, path) == FR_OK) { f_closedir(&dd); add_ent(pin[d], path, 'c', 0, 0); }
            }
        }
        int pinned = n_ent, seen_n = 0;
        bool more = false;
        if (f_opendir(&dd, card_dir) != FR_OK) { snprintf(card_dir, sizeof card_dir, "0:"); f_opendir(&dd, card_dir); }
        while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0])
        {
            size_t n = strlen(fi.fname);
            bool dir = fi.fattrib & AM_DIR;
            if (dir ? skip_dir(&fi) : (n < 5 || strcasecmp(fi.fname + n - 4, ".ptv") || (fi.fattrib & AM_HID))) continue;
            if (root && dir && (!strcasecmp(fi.fname, "MOVIES") || !strcasecmp(fi.fname, "PICOTUBE"))) continue;
            // (this page's: from the page's first on)
            if (seen_n++ < card_page * CARD_PAGE) continue;
            if (n_ent - pinned >= CARD_PAGE) { more = true; break; }
            char path[200], nm[64];
            snprintf(path, sizeof path, "%s/%s", card_dir, fi.fname);
            if (strlen(path) >= sizeof ents[0].ref) continue;
            if (dir) { snprintf(nm, sizeof nm, "%s", fi.fname); add_ent(nm, path, 'c', 0, 0); continue; }
            snprintf(nm, sizeof nm, "%.*s", (int)(n - 4 > 63 ? 63 : n - 4), fi.fname);
            if (add_ent(nm, path, 'm', (uint32_t)fi.fsize, 0)) ents[n_ent - 1].ms = card_ms_info(path, &ents[n_ent - 1]);
        }
        f_closedir(&dd);
        qsort(ents + pinned, (size_t)(n_ent - pinned), sizeof *ents, by_name);
        if (card_page > 0) add_ent("Previous ones", "-", 'Q', 0, 0);
        if (more) add_ent("More", "+", 'Q', 0, 0);
        // (the cursor: on the folder's first; an empty one: on "..")
        list_first = first < n_ent ? first : root ? 0 : 1;
    }
    if (card_dir[0] == '0') snprintf(path_txt, sizeof path_txt, "THE MICROSD CARD %s", card_dir[2] ? card_dir + 2 : "/");
    else snprintf(path_txt, sizeof path_txt, "THE MICROSD CARD, PARTITION %c %s", card_dir[0] + 1, card_dir[2] ? card_dir + 2 : "/");
    if (card_page) { size_t l = strlen(path_txt); snprintf(path_txt + l, sizeof path_txt - l, " (%d-)", card_page * CARD_PAGE + 1); }
    publish();
}

// ---------------------------------------------------------------- the card for the PC
// PicoAmp's "On the card" list asks over the USB cable (net/link.c):
//   "V"                    the partitions: "v 0: LABEL" each
//   "L PATH\tFROM"          a folder from its FROM-th: "d NAME", "f SIZE MS SCREEN BW BH
//                          SOUND LIMIT AVG\tLINK\tNAME" (a .PTV), then "+ NEXT" (more) or "."
//   "D PATH"               deletes a movie: "ok", "e WHY"
// a movie's header for it: 'M', 'N', 'U' read a packet at a time (little RAM)
static void pc_info(const char *path, uint32_t *ms, ent_t *e, char *src, size_t sn)
{
    FIL g;
    UINT br;
    uint8_t h[16];
    *ms = 0;
    src[0] = 0;
    if (f_open(&g, path, FA_READ) != FR_OK) return;
    if (f_read(&g, h, 4, &br) == FR_OK && br == 4 && !memcmp(h, "PTV1", 4))
        for (int k = 0; k < 3; k++)
        {
            FSIZE_t at = f_tell(&g);
            if (f_read(&g, h, 3, &br) != FR_OK || br != 3) break;
            unsigned len = (unsigned)h[1] | (unsigned)h[2] << 8;
            char t = (char)h[0];
            if (t == 'M' && len >= 10 && f_read(&g, h, 10, &br) == FR_OK && br == 10)
            {
                e->scr = h[1]; e->bw = h[2]; e->bh = h[3];
                *ms = le32(h + 6);
            }
            else if (t == 'N' && len >= 7 && f_read(&g, h, 7, &br) == FR_OK && br == 7 && h[0] == 1)
            {
                e->note = true;
                e->snd = (uint16_t)(h[1] | h[2] << 8);
                e->lim = (uint16_t)(h[3] | h[4] << 8);
                e->avg = (uint16_t)(h[5] | h[6] << 8);
            }
            else if (t == 'U')
            {
                UINT n = len < sn - 1 ? len : (UINT)(sn - 1);
                if (f_read(&g, src, n, &br) == FR_OK) src[br] = 0;
                for (char *c = src; *c; c++) if (*c == '\t' || *c == '\n') *c = ' ';
            }
            else if (t != 'M' && t != 'N') break;
            f_lseek(&g, at + 3 + len);
        }
    f_close(&g);
}

static size_t card_answer(const char *q, char *out, size_t cap)
{
    size_t n = 0;
    out[0] = 0;
#define PUT(...) do { int k_ = snprintf(out + n, cap - n, __VA_ARGS__); if (k_ > 0) n += (size_t)k_ < cap - n ? (size_t)k_ : cap - n - 1; } while (0)
    if (!mount()) { PUT("e NO CARD\n"); return n; }
    if (q[0] == 'V')
    {
        for (int v = 0; v <= 3; v++)
        {
            char d[3] = { (char)('0' + v), ':', 0 }, lb[24] = "";
            if (!mount_vol(v)) continue;
            f_getlabel(d, lb, NULL);
            PUT("v %s %s\n", d, lb);
        }
        int pv = card_dir[0] >= '0' && card_dir[0] <= '3' ? card_dir[0] - '0' : 0;
        if (pv) mount_vol(pv);                                      // (the MSX's own again)
        return n;
    }
    const char *path = q + 2;
    char pth[200];
    snprintf(pth, sizeof pth, "%s", path);
    char *tab = strchr(pth, '\t');
    long from = 0;
    if (tab) { from = atol(tab + 1); *tab = 0; }
    if (strlen(pth) < 2 || pth[0] < '0' || pth[0] > '3' || pth[1] != ':' || strstr(pth, "..")) { PUT("e BAD PATH\n"); return n; }
    if (!mount_vol(pth[0] - '0')) { PUT("e THE MSX PLAYS A MOVIE OF ANOTHER PARTITION\n"); return n; }
    if (q[0] == 'D')
    {
        if (!strcmp(pth, play_path) && open_) { PUT("e IT PLAYS ON THE MSX\n"); return n; }
        size_t l = strlen(pth);
        if (l < 5 || strcasecmp(pth + l - 4, ".ptv")) { PUT("e ONLY MOVIES\n"); return n; }
        FRESULT fr = f_unlink(pth);
        if (fr == FR_OK) PUT("ok\n"); else PUT("e CANNOT DELETE (%d)\n", (int)fr);
        if (fr == FR_OK && browsing && level == LV_CARD) { int c = cur; list_card(); cur = c < n_ent ? c : n_ent - 1; top = cur / BR_LIST * BR_LIST; }
        return n;
    }
    if (q[0] != 'L') { PUT("e ?\n"); return n; }
    DIR dd;
    static FILINFO fi;
    if (f_opendir(&dd, pth) != FR_OK) { PUT("e NO SUCH FOLDER\n"); return n; }
    long i = 0;
    bool more = false;
    while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0])
    {
        size_t l = strlen(fi.fname);
        bool dir = fi.fattrib & AM_DIR;
        if (dir ? skip_dir(&fi) : (l < 5 || strcasecmp(fi.fname + l - 4, ".ptv") || (fi.fattrib & AM_HID))) continue;
        if (i++ < from) continue;
        if (cap - n < 450) { more = true; i--; break; }             // (the rest: asked for again)
        if (dir) { PUT("d %s\n", fi.fname); continue; }
        char full[200], src[128];
        uint32_t ms = 0;
        ent_t e;
        memset(&e, 0, sizeof e);
        snprintf(full, sizeof full, "%s/%s", pth, fi.fname);
        pc_info(full, &ms, &e, src, sizeof src);
        PUT("f %lu %lu %u %u %u %u %u %u\t%s\t%s\n", (unsigned long)fi.fsize, (unsigned long)ms, e.scr, e.bw, e.bh,
            e.snd, e.note ? e.lim : 0, e.avg, src, fi.fname);
    }
    f_closedir(&dd);
    if (more) PUT("+ %ld\n", i); else PUT(".\n");
    int pv = card_dir[0] >= '0' && card_dir[0] <= '3' ? card_dir[0] - '0' : 0;
    if (pv && pv != pth[0] - '0') mount_vol(pv);
    return n;
#undef PUT
}

static void list_sources(void)
{
    media_made = made_info;
    level = LV_SOURCES;
    n_ent = 0;
    add_ent(".. (the card)", "", 'u', 0, 0);
    if (pclink_pc()[0])
    {
        add_ent("YouTube: search, or a link", "", 'Y', 0, 0);
        add_ent("The PC's screen (PicoAmp for Windows)", "", 'W', 0, 0);
        add_ent(link_usb() ? "Speed test: the USB cable to the PC" : "WiFi test: the speed to the PC", "", 'T', 0, 0);
    }
    for (int i = 0; i < media_count(); i++)
    {
        char r[12];
        snprintf(r, sizeof r, "%d", i);
        add_ent(media_name(i), r, 's', 0, 0);
    }
    snprintf(path_txt, sizeof path_txt, link_usb() ? "THE NETWORK (THROUGH THE USB CABLE)" : "THE NETWORK");
    publish();
    if (media_count() == 0) fail(pclink_pc()[0] ? "NO MEDIA SERVERS, NO PICOAMP" : "NOTHING FOUND (A: THE PC)");
}

static void folder_start(void)
{
    level = LV_FOLDER;
    n_ent = 0;
    add_ent("..", "", 'u', 0, 0);
    waiting = true;
}

static void open_entry(int i);
static void search(void);

// ---------------------------------------------------------------- the source
static void src_seek(uint32_t at)
{
    if (is_net) { play_sw = link_switches; ns_open(net_url, at); }
    else mv_seek(at);
}

// the next packet into pend: 1 there, 0 the end, -1 not yet (the network)
// the network's next packet is not (all) there: wait for it (-1); or the stream ended
// before the movie's index ('K', its real end): the server gave up on a long pause,
// the WiFi dropped it ... then it is asked again from where it is (Range), a few
// times; near the movie's end, or still nothing: the end (0)
static int net_short(void)
{
    if (!ns_done()) return -1;
    bool near_end = total_ms && clock_ms() + 2500 >= (int32_t)total_ms;
    if (near_end) return 0;
    if (ns_tell() != reopen_pos) { reopen_pos = ns_tell(); reopen_n = 0; }
    if (reopen_n >= 4) return 0;
    reopen_n++;
    ns_open(net_url, ns_tell());
    return -1;
}

static int next_packet(void)
{
    uint8_t h[3];
    if (is_net)
    {
        // (the network changed under it, the USB cable came or went: on from here)
        if (ns_done() && ns_failed() && link_switches != play_sw && !ns_avail()) { play_sw = link_switches; ns_open(net_url, ns_tell()); return -1; }
        if (!ns_peek(h, 3)) return net_short();
        size_t len = (size_t)h[1] | (size_t)h[2] << 8;
        if (h[0] == 'K' || h[0] == 'Z') return 0;
        if (len > PKT_MAX)
        {
            if (ns_avail() < 3 + len) return net_short();
            ns_skip(3 + len);
            pend_type = 0;
            pend_len = 0;
            return 1;
        }
        if (ns_avail() < 3 + len) return net_short();
        pend_pos = ns_tell();
        ns_skip(3);
        ns_read(pk, len);
        pend_type = h[0];
        pend_len = len;
    }
    else
    {
        pend_pos = mv_tell();
        UINT br = 0;
        if (mv_read(h, 3, &br) != FR_OK || br != 3) return 0;
        size_t len = (size_t)h[1] | (size_t)h[2] << 8;
        if (h[0] == 'K' || h[0] == 'Z') return 0;
        if (len > PKT_MAX) { mv_seek(mv_tell() + len); pend_type = 0; pend_len = 0; return 1; }
        if (len && (mv_read(pk, (UINT)len, &br) != FR_OK || br != len)) return 0;
        pend_type = h[0];
        pend_len = len;
    }
    if (!indexed && pend_type == 'F' && pend_len >= 7 && (pk[0] & 1))     // a key frame: noted for seeking
    {
        uint32_t ms = le32(pk + 3);
        note_key(pend_pos, ms);
    }
    return 1;
}

static uint32_t pend_ms(void) { return le32(pk + 3); }

static void read_index(const uint8_t *k, size_t n)
{
    unsigned c = n >= 2 ? (unsigned)k[0] | (unsigned)k[1] << 8 : 0;
    keys = 0;
    unsigned step = (c + KEYS - 1) / KEYS;           // (more than fit: every step-th)
    if (!step) step = 1;
    for (unsigned i = 0; i < c && keys < KEYS && 2 + i * 8 + 8 <= n; i += step)
    {
        key_ms[keys] = le32(k + 2 + i * 8);
        key_pos[keys] = le32(k + 6 + i * 8);
        keys++;
    }
    indexed = keys > 0;
}

// ---------------------------------------------------------------- a packet
static void take_m(void)
{
    if (pend_len < 12) return;
    version = pk[0];
    screen = pk[1] == 5 ? 5 : 8;
    box_w = pk[2] ? pk[2] : 128;
    box_h = pk[3] ? pk[3] : 106;
    uint32_t t = le32(pk + 6);
    if (t) total_ms = t;
    size_t at = 12;
    if (version >= 2 && pend_len >= 15) { snd_inside = pk[12] & 1; at = 15; }
    size_t n = pend_len - at;
    if (n) snprintf(title, sizeof title, "%.*s", (int)(n > 63 ? 63 : n), (const char *)pk + at);
}

// one packet taken (false: it waits, for room for the sound)
static bool take(void)
{
    if (pend_type == 'A' && pend_len > 4)
    {
        if (!have_snd) { pend = false; return true; }
        if (!snd_opened)
        {
            snd_opened = snd_open_stream(le32(pk));
            snd_volume(volume);
            if (paused) snd_pause(true);
            if (!snd_opened) { have_snd = false; clk_t0 = plat_ms() - le32(pk); pend = false; return true; }
        }
        if (snd_room() < pend_len - 4) return false;
        snd_feed(pk + 4, pend_len - 4);
    }
    else if (pend_type == 'P' && pend_len == 32) { memcpy(pend_pal, pk, 32); pal_due = true; }
    else if (pend_type == 'F')
    {
        if (dropping && pend_len >= 7 && (pend_ms() < drop_before || !(pk[0] & 1))) { pend = false; return true; }
        dropping = false;
        if (pal_due) { vs_decode(&dec, 'P', pend_pal, 32); pal_due = false; }
        if (vs_decode(&dec, 'F', pk, pend_len)) { have_pic = true; new_pic = true; pics++; }
    }
    else if (pend_type == 'M') take_m();
    else if (pend_type == 'I') vs_decode(&dec, 'I', pk, pend_len);
    pend = false;
    return true;
}

// ---------------------------------------------------------------- the clock
static int32_t clock_ms(void)
{
    if (have_snd)
    {
        if (snd_inside && !snd_opened) return (int32_t)drop_before;   // (its sound has not started yet)
        int32_t t = snd_ms();
        if (t < 0) { ended = true; return (int32_t)total_ms + 1000; }
        return t;
    }
    if (paused) return (int32_t)clk_paused;
    return (int32_t)(plat_ms() - clk_t0);
}

static void clock_set(uint32_t ms)
{
    if (have_snd && !snd_inside) snd_seek(ms);
    clk_t0 = plat_ms() - ms;
    clk_paused = ms;
}

// ---------------------------------------------------------------- play / stop
void movie_stop(void)
{
    if (!open_ && !starting) return;
    snd_close();
    if (is_net) ns_close();
    else mv_close();
    open_ = starting = false;
}

static void reset_movie(const char *name)
{
    eof = paused = ended = pend = pal_due = dropping = false;
    reopen_pos = 0;
    reopen_n = 0;
    have_pic = new_pic = false;
    snd_inside = snd_opened = have_snd = false;
    memset(&dec, 0, sizeof dec);
    keys = 0;
    indexed = false;
    total_ms = 0;
    drop_before = 0;
    version = 1;
    screen = 8; box_w = 128; box_h = 106;
    snprintf(title, sizeof title, "%.63s", name);
}

// the movie is there (its 'M' read): it plays
static void begin(const char *sound_path)
{
    pt_status[ST_PCSCREEN] = (uint8_t)screen;
    have_snd = false;
    if (snd_inside) have_snd = true;                 // (opened with its first 'A')
    else if (sound_path)
    {
        // version 1: NAME.MP3 or NAME.WAV beside it
        char sp[220];
        uint32_t secs = 0;
        snprintf(sp, sizeof sp, "%.*s.MP3", (int)(strlen(sound_path) - 4), sound_path);
        have_snd = snd_open(sp, &secs);
        if (!have_snd)
        {
            snprintf(sp, sizeof sp, "%.*s.WAV", (int)(strlen(sound_path) - 4), sound_path);
            have_snd = snd_open(sp, &secs);
        }
        if (!total_ms && secs) total_ms = secs * 1000u;
    }
    snd_volume(volume);
    clk_t0 = plat_ms();
    open_ = true;
    starting = false;
    pt_status[ST_KIND] = KIND_PLAY;
    pt_status[ST_NET] = NET_DONE;
    pcview_reset();
}

static bool open_file(void);
static void open_browser(void);
static void play_card(const ent_t *e)
{
    movie_stop();
    reset_movie(e->name);
    is_net = false;
    is_mem = false;
    if (f_open(&f, e->ref, FA_READ) != FR_OK) { fail("CANNOT OPEN THE MOVIE"); return; }
    if (open_file()) begin(e->ref);
}

// a movie from the card or flash: "PTV1", its 'M', its index ('K' at the end)
static bool open_file(void)
{
    uint8_t m[8];
    UINT br = 0;
    if (mv_read(m, 4, &br) != FR_OK || br != 4 || memcmp(m, "PTV1", 4)) { mv_close(); fail("NOT A PICOTUBE MOVIE"); return false; }
    if (next_packet() == 1 && pend_type == 'M') take_m();
    // version 2: its key pictures from the 'K' at the end
    uint32_t size = mv_size();
    if (version >= 2 && size > 11 && mv_seek(size - 7) == FR_OK && mv_read(m, 7, &br) == FR_OK && br == 7 && m[0] == 'Z')
    {
        uint32_t at = le32(m + 3);
        uint8_t h[3];
        if (at < size && mv_seek(at) == FR_OK && mv_read(h, 3, &br) == FR_OK && br == 3 && h[0] == 'K')
        {
            size_t n = (size_t)h[1] | (size_t)h[2] << 8;
            if (n <= sizeof pk && mv_read(pk, (UINT)n, &br) == FR_OK && br == n) read_index(pk, n);
        }
    }
    mv_seek(4);
    pend = false;
    next_packet();                                  // (the 'M' again: skipped)
    return true;
}

// the start: the title film (eyes that blink and smile), then the browser; any key
// or click goes on at once
static void play_title(void)
{
    movie_stop();
    reset_movie("MSX Music Video");
    is_net = false;
    is_mem = true;
    mem_at = 0;
    title_on = true;
    play_i = -1;
    play_vol = -1;
    play_path[0] = 0;
    if (open_file()) begin(NULL);
    else title_on = false;
}

static void title_end(void)
{
    title_on = false;
    movie_stop();
    reset_movie("");
    open_browser();
}

static void play_net(const ent_t *e)
{
    movie_stop();
    reset_movie(e->name);
    is_net = true;
    media_movie_url(e->ref, net_url, sizeof net_url);
    // first where its key pictures are (the last 7 bytes); a server that cannot: from the start
    if (!ns_open_tail(net_url, 7)) { fail(ns_error()); return; }
    news("OPENING ...");
    open_step = 1;
    starting = true;
}

// the network's opening steps (from movie_poll)
static void net_opening(void)
{
    if (open_step == 1)
    {
        uint8_t b[7];
        if (ns_avail() < 7 && !ns_done()) return;
        if (!ns_failed() && ns_read(b, 7) == 7 && b[0] == 'Z' && b[1] == 4)
        {
            k_at = le32(b + 3);
            ns_open(net_url, k_at);
            open_step = 2;
            return;
        }
        ns_open(net_url, 0);                        // (no index: no seeking)
        open_step = 3;
        return;
    }
    if (open_step == 2)
    {
        uint8_t b[3];
        size_t n = 0;
        bool head = ns_peek(b, 3) && b[0] == 'K';
        if (head) n = (size_t)b[1] | (size_t)b[2] << 8;
        if (!(head && ns_avail() >= 3 + n) && !ns_done()) return;
        if (head && n <= sizeof pk && ns_avail() >= 3 + n) { ns_skip(3); ns_read(pk, n); read_index(pk, n); }
        ns_open(net_url, 0);
        open_step = 3;
        return;
    }
    // the start: "PTV1" and its 'M'
    if (ns_failed() && ns_done()) { starting = false; fail(ns_error()); return; }
    if (ns_avail() < 4)
    {
        if (ns_done()) { starting = false; fail("NOT A PICOTUBE MOVIE"); }
        return;
    }
    uint8_t m[4];
    ns_peek(m, 4);
    if (memcmp(m, "PTV1", 4)) { ns_close(); starting = false; fail("NOT A PICOTUBE MOVIE"); return; }
    uint8_t h[3];
    if (ns_avail() < 7) return;
    uint8_t hm[7];
    ns_peek(hm, 7);
    memcpy(h, hm + 4, 3);
    size_t n = (size_t)h[1] | (size_t)h[2] << 8;
    if (ns_avail() < 7 + n && !ns_done()) return;
    ns_skip(4);
    if (next_packet() == 1 && pend_type == 'M') take_m();
    pend = false;
    if (!snd_inside) { /* (a version 1 movie: its sound is not streamed) */ }
    begin(NULL);
}

// ---------------------------------------------------------------- seeking
static void seek_to(int32_t target)
{
    if (target < 0) target = 0;
    if (total_ms && (uint32_t)target > total_ms) target = (int32_t)total_ms;
    if (indexed)
    {
        // the key picture at or before it, and its sound
        int k = 0;
        while (k + 1 < keys && key_ms[k + 1] <= (uint32_t)target) k++;
        src_seek(key_pos[k]);
        pend = pal_due = eof = ended = false;
        dropping = true;
        drop_before = key_ms[k];
        if (have_snd && snd_inside) { snd_close(); snd_opened = false; }
        else clock_set(key_ms[k]);
        new_pic = true;
        return;
    }
    if (is_net) return;                             // (a version 1 movie from the network: no seeking)
    target = target / 1000 * 1000;                  // (the sound goes to whole seconds)
    // the key frames ahead: by the packets' heads only
    if (!keys || key_ms[keys - 1] < (uint32_t)target)
    {
        mv_seek(keys ? key_pos[keys - 1] : 4u);
        uint8_t h[3], fh[7];
        UINT br = 0;
        while (mv_read(h, 3, &br) == FR_OK && br == 3)
        {
            size_t len = (size_t)h[1] | (size_t)h[2] << 8;
            uint32_t at = mv_tell() - 3u;
            if (h[0] == 'F' && len >= 7)
            {
                if (mv_read(fh, 7, &br) != FR_OK || br != 7) break;
                uint32_t ms = le32(fh + 3);
                if (fh[0] & 1) note_key(at, ms);
                if (ms > (uint32_t)target) break;
                len -= 7;
            }
            mv_seek(mv_tell() + len);
        }
    }
    int k = 0;
    while (k + 1 < keys && key_ms[k + 1] <= (uint32_t)target) k++;
    mv_seek(keys ? key_pos[k] : 4u);
    pend = pal_due = eof = false;
    while (next_packet() == 1)
    {
        if (pend_type == 'F' && pend_ms() >= (uint32_t)target) { pend = true; break; }
        take();
    }
    clock_set((uint32_t)target);
    ended = false;
    new_pic = true;
}

// ---------------------------------------------------------------- the MSX
static void open_entry(int i)
{
    if (i < 0 || i >= n_ent) { fail("NOT IN THE LIST"); return; }
    ent_t e = ents[i];
    switch (e.kind)
    {
    case 'm': case 'n': player = true; browsing = false; play_entry(i); return;
    case 'N':
        if (!pclink_net()) { fail("NO WIFI"); return; }
        if (!media_search(pclink_pc())) { fail(media_error()); return; }
        news("LOOKING IN THE NETWORK ...");
        level = LV_SOURCES;
        waiting = true;
        return;
    case 's':
        snprintf(path_txt, sizeof path_txt, "%s", e.name);
        news("ASKING ...");
        folder_start();
        if (!media_open(atoi(e.ref), add_ent)) { waiting = false; fail("BUSY"); }
        return;
    case 'd':
    {
        size_t l = strlen(path_txt);
        snprintf(path_txt + l, sizeof path_txt - l, " / %s", e.name);
        news("ASKING ...");
        folder_start();
        if (!media_enter(e.ref, add_ent)) { waiting = false; fail("TOO DEEP"); }
        return;
    }
    case 'Y': editing = true; new_pic = true; return;               // the search box
    case 'W': to_watch = true; return;                              // the MSX's W (the movie stops)
    case 'T':
        // (a movie over the WiFi would take its share: it stops)
        if (is_net && (open_ || starting)) movie_stop();
        testing = true;
        wt_start();
        new_pic = true;
        return;
    case 'y':
        // the PC makes it; it plays as soon as it can
        if (making && strcmp(make_id, e.ref)) { fail("THE PC IS MAKING ANOTHER"); return; }
        {
            char o[64];
            if (!yo_rate_set) yo_rate = link_usb() ? 3 : 0;
            snprintf(o, sizeof o, "&r=%d&m=%s&b=%d&k=%d", yo_rates[yo_rate], yo_modes[yo_mode], yo_light, yo_snds[yo_snd]);
            if (!yt_get(e.ref, o)) { fail(yt_error()); return; }
        }
        making = true;
        make_st = MK_GET;
        snprintf(make_id, sizeof make_id, "%s", e.ref);
        snprintf(make_name, sizeof make_name, "%s", e.name);
        news("ASKING THE PC ...");
        return;
    case 'P':                                                       // YouTube's next / previous page
        yt_page += e.ref[0] == '+' ? 1 : -1;
        if (yt_page < 1) yt_page = 1;
        search();
        return;
    case 'c':                                                       // a folder on the card (or a partition)
        snprintf(card_dir, sizeof card_dir, "%s", e.ref);
        card_page = 0;
        list_card();
        return;
    case 'Q':                                                       // a big folder's next / previous ones
        card_page += e.ref[0] == '+' ? 1 : -1;
        if (card_page < 0) card_page = 0;
        list_card();
        return;
    case 'u':
        if (level == LV_CARD)
        {
            // up: the folder's parent (its name the cursor's)
            char was[64];
            char *sl = strrchr(card_dir, '/'), wref[168];
            snprintf(was, sizeof was, "%s", sl ? sl + 1 : "");
            snprintf(wref, sizeof wref, "%s", card_dir);
            if (sl && sl > card_dir + 2) *sl = 0;
            else if (sl) card_dir[2] = 0;                           // (a partition's top)
            else snprintf(card_dir, sizeof card_dir, "0:");         // (a partition: the card's top)
            card_page = 0;
            list_card();
            for (int k = 0; k < n_ent; k++) if (ents[k].kind == 'c' && (!strcmp(ents[k].name, was) || !strcmp(ents[k].ref, wref))) { cur = k; top = cur / BR_LIST * BR_LIST; break; }
            return;
        }
        if (level == LV_SOURCES || level == LV_YT) { if (level == LV_YT) list_sources(); else list_card(); return; }
        if (media_at_top()) { list_sources(); return; }
        { char *sl = strrchr(path_txt, '/'); if (sl && sl > path_txt + 1) sl[-1] = 0; }
        folder_start();
        if (!media_up(add_ent)) { waiting = false; list_sources(); }
        return;
    }
    fail("?");
}

void movie_command(int c, uint8_t arg)
{
    (void)arg;
    if (c == CMD_PLAYER)
    {
        // the start: the player's screen, with a movie or none
        player = true;
        browsing = helping = to_menu = to_watch = editing = false;
        new_pic = true;
        if (!title_done) { title_done = true; title_wait = true; title_t0 = plat_ms(); }   // (the first start: the title film, soon)
    }
    else if (c == CMD_STOP)
    {
        fetch_stop(); media_cancel(); waiting = false; movie_stop();
        player = browsing = helping = to_menu = to_watch = editing = testing = false;
        wt_stop();
        pt_status[ST_PLAYER] = 0;
        pt_status[ST_PCSCREEN] = 0;
    }
}

// ---------------------------------------------------------------- next, previous
static bool is_movie(int i) { return i >= 0 && i < n_ent && (ents[i].kind == 'm' || ents[i].kind == 'n'); }

// the next (dir 1) or previous (-1) movie of the list: shuffled, at random;
// at the end again from the start with repeat; -1: none
static int neighbour(int dir)
{
    int from = play_gen == list_gen ? play_i : -1, movies = 0;
    for (int i = 0; i < n_ent; i++) if (is_movie(i)) movies++;
    if (!movies) return -1;
    if (shf && movies > 1)
    {
        rnd = rnd * 1103515245u + 12345u;
        int k = (int)((rnd >> 16) % (unsigned)(movies - 1));
        for (int i = 0; i < n_ent; i++)
            if (is_movie(i) && i != from && k-- == 0) return i;
    }
    for (int i = from + dir; i >= 0 && i < n_ent; i += dir) if (is_movie(i)) return i;
    if (!rep) return -1;
    for (int i = dir > 0 ? 0 : n_ent - 1; i >= 0 && i < n_ent; i += dir) if (is_movie(i)) return i;
    return -1;
}

static void play_entry(int i)
{
    if (!is_movie(i)) return;
    if (making && strcmp(ents[i].ref + 1, make_id)) making = false;
    play_i = i;
    play_gen = list_gen;
    ent_t e = ents[i];
    snprintf(play_name, sizeof play_name, "%s", e.name);
    play_vol = e.kind == 'm' ? e.ref[0] - '0' : -1;
    snprintf(play_path, sizeof play_path, "%s", e.kind == 'm' ? e.ref : "");
    play_kind = e.kind;
    if (e.kind == 'm') play_card(&e); else play_net(&e);
}

static bool stopped(void) { return player && !open_ && !starting; }

// the movie that plays in the list now (the browser may have gone elsewhere): by
// its name; a movie of the card when the list is not the card's: the card listed again
static void find_playing(void)
{
    for (int pass = 0; pass < 2; pass++)
    {
        for (int i = 0; i < n_ent; i++)
            if (is_movie(i) && !strcmp(ents[i].name, play_name)) { play_i = i; play_gen = list_gen; return; }
        if (pass || play_kind != 'm' || browsing || waiting || fetch_busy()) return;
        int c = cur, t = top;
        list_card();
        if (!browsing) { cur = c < n_ent ? c : 0; top = t; }
    }
}

static void set_volume(int v)
{
    volume = v < 0 ? 0 : v > 100 ? 100 : v;
    snd_volume(mute ? 0 : volume);
}

// The player's keys (PicoAmp's): SPACE pause / play, S stop, N / P next /
// previous, , . (and left / right) 10 s, + = - (and up / down) the volume, M
// mute, H shuffle, R repeat, E the equalizer's next preset; and PicoTube's
// own (letters PicoAmp leaves free): V spectrum / scope / none, X dark, B
// the background, K counting down
// O: the browser (the card's list read again; the first time PicoAmp's new ones too)
static void open_browser(void)
{
    browsing = true;
    status[0] = 0;
    if (waiting || fetch_busy()) { new_pic = true; return; }
    if (!n_ent) { news("THE MICROSD CARD ..."); if (!(mount() && fetch_start(list_card))) list_card(); }
    else if (level == LV_CARD) { int c = cur; list_card(); if (c < n_ent && play_i < 0) { cur = c; top = cur / BR_LIST * BR_LIST; } }
    new_pic = true;
}

static void yt_add(const char *title, const char *id, uint32_t ms) { add_ent(title, id, 'y', 0, ms); }

static void search(void)
{
    editing = false;
    level = LV_YT;
    n_ent = 0;
    add_ent("..", "", 'u', 0, 0);
    add_ent("A new search", "", 'Y', 0, 0);
    if (yt_page > 1)
    {
        char t[40];
        snprintf(t, sizeof t, "Previous page (%d-%d)", (yt_page - 2) * 15 + 1, (yt_page - 1) * 15);
        add_ent(t, "-", 'P', 0, 0);
    }
    snprintf(path_txt, sizeof path_txt, "YOUTUBE: %.50s%s", edit[0] ? edit : "THE LINK ON THE PC'S CLIPBOARD", "");
    if (yt_page > 1) { size_t l = strlen(path_txt); snprintf(path_txt + l, sizeof path_txt - l, " (PAGE %d)", yt_page); }
    publish();
    if (!yt_search(edit, yt_page, yt_add)) { fail(yt_error()); return; }
    yt_wait = true;
    news("THE PC SEARCHES ...");
}

static void edit_key(int k)
{
    size_t n = strlen(edit);
    if (k == 0x0D) { yt_page = 1; search(); }
    else if (k == 0x1B) editing = false;
    else if (k == 0x08) { if (n) edit[n - 1] = 0; }
    else if (k >= 0x20 && k < 0x7F && n + 1 < sizeof edit) { edit[n] = (char)k; edit[n + 1] = 0; }
    new_pic = true;
}

static void delete_now(void)
{
    int i = del_i;
    del_i = -1;
    if (i < 0 || i >= n_ent) return;
    ent_t *e = &ents[i];
    bool plays = player && (open_ || starting) && play_gen == list_gen && i == play_i;
    if (plays) movie_stop();
    if (e->kind == 'm')
    {
        if (f_unlink(e->ref) != FR_OK) { fail("IT CANNOT BE DELETED"); return; }
        char l[BR_COLS + 1];
        snprintf(l, sizeof l, "DELETED: %.60s", e->name);
        int c = cur;
        list_card();
        cur = c < n_ent ? c : n_ent - 1;
        top = cur / BR_LIST * BR_LIST;
        news(l);
        return;
    }
    // the PC's (into its recycle bin)
    if (!yt_delete(e->ref + 1)) { fail(yt_error()); return; }
    snprintf(del_name, sizeof del_name, "%s", e->name);
    del_wait = true;
    news("THE PC DELETES IT ...");
}

// PICOTUBE_DUAL: A goes back to PicoAmp. The MSX is told by ST_PCSCREEN FDh,
// goes to its RAM and says so (CMD_BYE); without it the restart comes anyway
static bool to_amp;
static uint32_t to_amp_at;

static void go_picoamp(void)
{
#ifdef PICOTUBE_DUAL
    if (to_amp) return;
    movie_stop();
    to_amp = true;
    to_amp_at = plat_ms();
#endif
}

static void browser_key(int k)
{
    if (editing) { edit_key(k); return; }
    if (k >= 'a' && k <= 'z') k -= 32;
    if (del_i >= 0)
    {
        // DELETE ...? Y: yes, any other key no
        if (k == 'Y') delete_now();
        else { del_i = -1; status[0] = 0; }
        new_pic = true;
        return;
    }
    if (k == 'D' && n_ent && !waiting && !yt_wait && !del_wait)
    {
        const ent_t *e = &ents[cur];
        if (e->kind == 'm' || (e->kind == 'n' && e->ref[0] == '\x01'))
        {
            char l[BR_COLS + 1];
            del_i = cur;
            snprintf(l, sizeof l, "DELETE %.50s%s? Y: YES, ANOTHER KEY: NO", e->name, e->kind == 'm' ? " FROM THE CARD" : " ON THE PC");
            fail(l);
        }
        else fail("D: ONLY A MOVIE ON THE CARD OR PICOAMP'S ON THE PC");
        new_pic = true;
        return;
    }
    if (level == LV_YT)
    {
        bool ch = true;
        if (k == 'R') { yo_rate = (yo_rate + 1) % 4; yo_rate_set = true; }
        else if (k == 'V') yo_mode = (yo_mode + 1) % 3;
        else if (k == 'L') yo_light = yo_light >= 3 ? -2 : yo_light + 1;
        else if (k == 'S') yo_snd = (yo_snd + 1) % 3;
        else if (k == 'N' || k == 'P')
        {
            for (int i = 0; i < n_ent; i++)
                if (ents[i].kind == 'P' && ents[i].ref[0] == (k == 'N' ? '+' : '-') && !yt_wait) { open_entry(i); break; }
        }
        else ch = false;
        if (ch) { new_pic = true; return; }
    }
    int last = n_ent - 1;
    switch (k)
    {
    case 0x1E: if (cur > 0) cur--; break;                                   // up
    case 0x1F: if (cur < last) cur++; break;                                // down
    case 0x1D: cur = cur >= BR_LIST ? cur - BR_LIST : 0; break;             // left: a page up
    case 0x1C: cur = cur + BR_LIST <= last ? cur + BR_LIST : last; break;   // right: a page down
    case 0x0D: if (!waiting && !yt_wait && n_ent) { status[0] = 0; open_entry(cur); } break;
    case 0x08: if (!waiting && !yt_wait && up_index() >= 0) { status[0] = 0; open_entry(up_index()); } break;
    case 0x1B: browsing = false; break;                                     // the player again
    case 'F':                                                               // PicoAmp's new movies, now
        if (waiting || fetch_busy()) break;
        level = LV_CARD;
        if (!(mount() && fetch_start(list_card))) list_card();
        break;
    case '?': helping = true; break;
    case 'A': case 'a': go_picoamp(); break;
    case ' ': case '+': case '=': case '-': case 'M': return;               // (the player's: below)
    default: break;
    }
    if (cur < 0) cur = 0;
    if (cur < top) top = cur / BR_LIST * BR_LIST;
    if (cur >= top + BR_LIST) top = cur / BR_LIST * BR_LIST;
    new_pic = true;
}

void movie_key(int k)
{
    if (!player) return;
    if (title_on || title_wait) { title_wait = false; title_end(); return; }     // (any key: on to the app)
    if (testing)
    {
        int u = k >= 'a' && k <= 'z' ? k - 32 : k;
        if (u == 0x1B || u == 'X') { testing = false; wt_stop(); }
        else if (u == 0x0D || u == ' ') { if (!wt_state()->running) wt_start(); }
        new_pic = true;
        return;
    }
    if (helping)
    {
        int u = k >= 'a' && k <= 'z' ? k - 32 : k;
        if (u == 0x1B || u == '?' || u == 'X' || u == 0x0D) { helping = false; new_pic = true; return; }
        if (u == 'T') { helping = false; to_menu = true; return; }
        if (u == 0x1C || u == 0x1D || u == 0x1F || u == 0x1E) { help_page ^= 1; new_pic = true; return; }
        if (u != ' ' && u != '+' && u != '=' && u != '-' && u != 'M') return;
    }
    else if (browsing)
    {
        if (editing) { browser_key(k); return; }
        int u = k >= 'a' && k <= 'z' ? k - 32 : k;
        if (u != ' ' && u != '+' && u != '=' && u != '-' && u != 'M') { browser_key(k); return; }
    }
    if (k >= 'a' && k <= 'z') k -= 32;
    switch (k)
    {
    case 'O': open_browser(); break;
    case '?': helping = true; break;
    case 0x1B: open_browser(); break;       // ESC: the browser too (the menu: ? then T, or X)
    case ' ':
        if (stopped() || ended) { if (play_gen != list_gen) find_playing(); if (play_gen == list_gen) play_entry(play_i); break; }   // (at the end: from the start)
        if (!open_) break;
        paused = !paused;
        if (have_snd && (!snd_inside || snd_opened)) snd_pause(paused);
        if (paused) clk_paused = (uint32_t)clock_ms();
        else clk_t0 = plat_ms() - clk_paused;
        break;
    case 'S': movie_stop(); paused = false; ended = false; have_pic = false; new_pic = true; break;
    case 'N': case 'P': { int j = neighbour(k == 'N' ? 1 : -1); if (j >= 0) play_entry(j); break; }
    case 0x1C: case '.': if (open_) seek_to(clock_ms() + 10000); break;
    case 0x1D: case ',': if (open_) seek_to(clock_ms() - 10000); break;
    case 0x1E: case '+': case '=': set_volume(volume + 5); break;
    case 0x1F: case '-': set_volume(volume - 5); break;
    case 'M': mute = !mute; set_volume(volume); break;
    case 'H': shf = !shf; break;
    case 'R': rep = !rep; break;
    case 'E': eq_i = (uint8_t)((eq_i + 1) % 8); pva_eq_set(eq_tab[eq_i]); break;
    case 'V': viz_mode = (uint8_t)((viz_mode + 1) % 3); break;
    case 'X': dark = !dark; break;
    case 'B': bg_i = (uint8_t)((bg_i + 1) % sizeof bgs); break;
    case 'K': countdown = !countdown; break;
    case 'A': go_picoamp(); break;
    default: return;
    }
    new_pic = true;
}

// The mouse (as PicoAmp's): x 0-255 (SCREEN 7: a column of 2 pixels), y 0-211;
// button 1 left, 2 right
void movie_click(int b, int x, int y, int mode)
{
    if (!player) return;
    if (title_on || title_wait) { title_wait = false; title_end(); return; }
    if (mode == VM_BROWSE)
    {
        int row = (y - 2) / 8, col = x * 2 / 6;
        if (y >= 2 && row == 0 && col >= BOX_Q)
        {
            if (col < BOX_Q + 3) movie_key('?');                                 // ? (in the help page: closes it)
            else movie_key(0x1B);                                                 // X: close
            return;
        }
        if (testing) { movie_key(b == 2 ? 0x1B : 0x0D); return; }
        if (helping) { if (b == 2 || y >= 2) movie_key(0x1B); return; }
        if (b == 2) { movie_key(up_index() >= 0 ? 0x08 : 0x1B); return; }   // back, else the player
        int i = top + row - 2;
        if (y < 2 || row < 2 || row >= 2 + BR_LIST || i >= n_ent) return;
        if (i == cur) movie_key(0x0D);                                          // again: open it
        else { cur = i; new_pic = true; }
        return;
    }
    if (b == 2) { movie_key('O'); return; }
    if (mode != VM_PC8) { movie_key(' '); return; }                            // (SCREEN 5: the picture only)
    if (y < 10)
    {
        if (x >= 244) to_menu = true;                                           // X: the MSX's menu
        else if (x >= 232) movie_key('?');
        return;
    }
    if (y < 37) { movie_key(x < 100 ? 'K' : 'O'); return; }                    // the time; the title
    if (y < 46)
    {
        // the seek bar: there (its key picture before)
        if (open_ && total_ms && x >= 4)
        {
            int k = x - 4 > 236 ? 236 : x - 4;
            seek_to((int32_t)((uint64_t)total_ms * (uint32_t)k / 236u));
            new_pic = true;
        }
        return;
    }
    if (y < 155) { movie_key(' '); return; }                                   // the picture: pause / play
    if (y < 201) { movie_key('V'); return; }                                   // the spectrum / scope
    // PicoAmp's bottom row
    if (x < 56)
    {
        static const char ctl[7] = { 'P', ',', ' ', ' ', 'S', '.', 'N' };
        int i = x / 8;
        if (i == 2 && open_ && !paused) return;                                 // (play: it plays)
        if (i == 3 && (!open_ || paused)) return;                               // (pause: it is)
        movie_key(ctl[i]);
    }
    else if (x >= 64 && x < 88) movie_key('H');
    else if (x >= 96 && x < 120) movie_key('R');
    else if (x >= 128 && x < 176) movie_key('E');
    else if (x >= 176 && x < 202) movie_key('M');
    else if (x >= 202)
    {
        int i = (x - 202) / 6;                                                  // a volume block: that loud
        if (i > 7) i = 7;
        if (mute) { mute = false; }
        set_volume((i + 1) * 100 / 8);
        new_pic = true;
    }
}

// YouTube: the search's answer; the movie the PC makes: how far (each second),
// and when it can start, it plays (from /movies/yt/file, as it grows)
static void yt_step(uint32_t now)
{
    if (yt_state() == YT_BUSY) return;
    if (del_wait)
    {
        del_wait = false;
        if (yt_state() == YT_FAILED) { fail(yt_error()); return; }
        for (int i = 0; i < n_ent; i++)
            if (!strcmp(ents[i].name, del_name) && ents[i].kind == 'n')
            {
                memmove(ents + i, ents + i + 1, (size_t)(n_ent - i - 1) * sizeof *ents);
                n_ent--;
                if (cur >= n_ent) cur = n_ent - 1;
                if (cur < 0) cur = 0;
                list_gen++;
                break;
            }
        char l[BR_COLS + 1];
        snprintf(l, sizeof l, "DELETED ON THE PC (ITS RECYCLE BIN): %.40s", del_name);
        news(l);
        return;
    }
    if (yt_wait)
    {
        yt_wait = false;
        if (yt_state() == YT_FAILED) fail(yt_error());
        else
        {
            int first = yt_page > 1 ? 3 : 2;
            if (yt_found() >= 15)
            {
                char t[40];
                snprintf(t, sizeof t, "Next page (%d-%d)", yt_page * 15 + 1, (yt_page + 1) * 15);
                add_ent(t, "+", 'P', 0, 0);
            }
            publish();
            if (!yt_found()) fail("NOTHING FOUND"); else cur = first;
        }
        new_pic = true;
        return;
    }
    if (!making) return;
    if (make_st == MK_GET)
    {
        // the answer to get: "ok", or why not
        if (yt_state() == YT_FAILED) { making = false; fail(yt_error()); return; }
        make_st = MK_WAIT;
        make_poll = now - 1000u;
        return;
    }
    if (make_st == MK_WAIT)
    {
        if (now - make_poll >= 1000u && yt_ask_status()) make_st = MK_ASK;
        return;
    }
    // MK_ASK: its answer
    make_st = MK_WAIT;
    make_poll = now;
    if (yt_state() == YT_FAILED) return;                // (asked again in a second)
    const yt_status_t *y = yt_status();
    if (!strcmp(y->phase, "failed")) { making = false; fail(y->msg[0] ? y->msg : "THE PC COULD NOT MAKE IT"); return; }
    if (!y->ready)
    {
        char l[BR_COLS + 1];
        const char *what = !strcmp(y->phase, "fetch") ? "FETCHES IT" : !strcmp(y->phase, "sound") ? "MAKES ITS SOUND" : "MAKES THE MOVIE";
        snprintf(l, sizeof l, "THE PC %s: %d%%  %.50s", what, y->pct < 0 ? 0 : y->pct, make_name);
        news(l);
        return;
    }
    // it plays: its entry (in this list, or added to it) now a network movie
    making = false;
    int i = 0;
    while (i < n_ent && !(ents[i].kind == 'y' && !strcmp(ents[i].ref, make_id))) i++;
    if (i == n_ent && !add_ent(make_name, make_id, 'y', 0, y->ms)) { fail("THE LIST IS FULL"); return; }
    snprintf(ents[i].ref, sizeof ents[i].ref, "\x02%s", make_id);
    ents[i].kind = 'n';
    if (y->ms) ents[i].ms = y->ms;
    status[0] = 0;
    player = true;
    browsing = false;
    play_entry(i);
}

void movie_poll(uint32_t now)
{
    // the title film: half a second for the screen to be there, then it plays; at its
    // end (its clock past its length) straight on to the app
    if (title_wait && now - title_t0 >= 600u) { title_wait = false; play_title(); title_t0 = now; }
    if (title_on && open_ && ((total_ms && clock_ms() >= (int32_t)total_ms) || now - title_t0 > total_ms + 2500u)) title_end();
    link_card_answer = card_answer;                 // (PicoAmp's questions about the card)
    fetch_poll(now);
    media_poll();
    ns_poll();
    if (waiting && media_state() != MEDIA_BUSY)
    {
        waiting = false;
        if (media_state() == MEDIA_FAILED) fail(media_error());
        else if (level == LV_SOURCES) list_sources();
        else publish();
    }
    if (starting) net_opening();
    yt_poll();
    yt_step(now);
    if (testing) { static uint32_t shown; wt_poll(now); if (now - shown >= 500u) { shown = now; new_pic = true; } }
    pt_status[ST_PLAYER] = player ? 1 : 0;
    if (to_amp && now - to_amp_at >= 1500u) plat_to_picoamp(1);     // (no word from the MSX)
    // the screen the MSX shows: the browser (SCREEN 7), the movie's (5 or 8), the
    // player without one (8); FFh: back to its menu (Q)
    if (player)
        pt_status[ST_PCSCREEN] = to_amp ? 0xFD : to_menu ? 0xFF : to_watch ? 0xFE : (browsing || helping || testing) ? 7 : (open_ || starting) ? (uint8_t)screen : 8;
    pva_viz_poll(open_ && !paused && have_snd);
    if (!open_) return;
    if (have_snd) snd_pump();
    int32_t t = clock_ms();
    for (int i = 0; i < PER_POLL && !eof; i++)
    {
        if (!pend)
        {
            int r = next_packet();
            if (r < 0) break;                               // (the network: not yet there)
            if (r == 0) { eof = true; if (snd_inside) snd_feed_end(); break; }
            pend = true;
        }
        if (pend_type == 'F' && !dropping && (int32_t)pend_ms() > t) break;     // its time has not come
        if (!take()) break;                                 // (the sound has no room yet)
    }
    if (eof && !have_snd && (uint32_t)t > total_ms + 500u) ended = true;
    // (and whatever the sound does: past its length with all read, it has ended)
    if (eof && !paused && t > 0 && (uint32_t)t > total_ms + 1500u) ended = true;
    {
        // (and when its clock stands still, all read: the end too)
        static int32_t last_t;
        static uint32_t still_at;
        if (!eof || paused || t != last_t) { last_t = t; still_at = now; }
        else if (now - still_at > 2000u) ended = true;
    }
    if (ended && title_on) { title_end(); return; }
    if (ended && play_gen != list_gen) find_playing();
    if (eof && have_snd && snd_inside && !snd_opened) ended = true;
    if (ended && play_gen == list_gen)
    {
        // the end: the next movie of the list (shuffled, again with repeat), else it stays at its end
        int j = neighbour(1);
        if (j >= 0 && (j != play_i || rep)) play_entry(j);
    }
    if (now - pics_t0 >= 1000u)
    {
        in_fps10 = (unsigned)((pics - pics_n0) * 10000u / (now - pics_t0));
        pics_t0 = now;
        pics_n0 = pics;
    }
}

static void mmss(char *o, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000u;
    snprintf(o, n, "%u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
}

// the name as it shows: whole when it fits, else held a moment, then
// scrolling by once (a character at a time), and held again
static void ticker(char *o, uint32_t now)
{
    static char last[64];
    static uint32_t t0;
    size_t n = strlen(title);
    if (strcmp(last, title)) { snprintf(last, sizeof last, "%s", title); t0 = now; }
    if (n <= UI_TITLE) { snprintf(o, UI_TITLE + 1, "%s", title); return; }
    const uint32_t hold = 4000u, step = 180u;
    size_t loop = n + 4;                            // (four spaces, then the start again)
    uint32_t t = now - t0, run = (uint32_t)loop * step;
    size_t at = 0;
    if (t >= hold) { at = (size_t)((t - hold) / step); if (t - hold >= run) { t0 = now; at = 0; } }
    for (size_t i = 0; i < UI_TITLE; i++)
    {
        size_t k = (at + i) % loop;
        o[i] = k < n ? title[k] : ' ';
    }
    o[UI_TITLE] = 0;
}

static void player_state(ui_state *u, uint32_t now)
{
    memset(u, 0, sizeof *u);
    u->bg = bgs[bg_i];
    u->dark = dark;
    u->viz = viz_mode;
    // PLAYING 2/5: the movie among the list's movies
    int k = 0, movies = 0;
    for (int i = 0; i < n_ent; i++) if (is_movie(i)) { movies++; if (i == play_i && play_gen == list_gen) k = movies; }
    const char *st = starting ? "OPENING" : stopped() ? "STOPPED" : ended ? "THE END" : paused ? "PAUSED" : "PLAYING";
    if (title_on || title_wait) snprintf(u->top, sizeof u->top, "WELCOME");
    else if (k) snprintf(u->top, sizeof u->top, "%s %d/%d", st, k, movies);
    else snprintf(u->top, sizeof u->top, "%s", st);
    int32_t t = open_ ? clock_ms() : 0;
    if (t < 0) t = 0;
    if (total_ms && (uint32_t)t > total_ms) t = (int32_t)total_ms;
    if (countdown && total_ms) { char h[12]; hms(h, sizeof h, total_ms - (uint32_t)t); snprintf(u->time, sizeof u->time, "-%s", h); }
    else hms(u->time, sizeof u->time, (uint32_t)t);
    if (play_i < 0 && !open_ && !starting) snprintf(u->title, sizeof u->title, "O: CHOOSE A MOVIE");
    else ticker(u->title, now);
    // what it is: from where, the pictures a second in and shown (the network: how full its buffer is)
    if (is_net) snprintf(u->info, sizeof u->info, "NET %u/%u FPS B%u%%", (in_fps10 + 5) / 10, (pt_fps10(now) + 5) / 10, (unsigned)(ns_avail() * 100u / NS_RING));
    else snprintf(u->info, sizeof u->info, "SD %u/%u FPS", (in_fps10 + 5) / 10, (pt_fps10(now) + 5) / 10);
    if (title_on || title_wait) { snprintf(u->info, sizeof u->info, "BY JZZY & CLAUDE"); if (title_wait) snprintf(u->title, sizeof u->title, "MSX Music Video"); }
    u->knob = total_ms ? (uint8_t)((uint64_t)(uint32_t)t * 236u / total_ms) : 0;
    if (open_ && have_snd)
    {
        pva_viz_get(u->lv, u->peak, u->vu);
        pva_viz_scope(u->scope);
    }
    u->state = stopped() || ended ? UI_STOP : paused ? UI_PAUSE : UI_PLAY;
    u->shf = shf;
    u->rep = rep;
    u->mute = mute;
    u->vol = (uint8_t)((volume * 8 + 50) / 100);
    snprintf(u->eq, sizeof u->eq, "%s", eq_names[eq_i]);
}

// the browser's screen: PicoAmp's colours, the list with lengths and sizes
static void br_put(br_row *r, int col, const char *t, uint8_t fg, int max)
{
    for (int i = 0; t[i] && i < max && col + i < BR_COLS; i++) { r->t[col + i] = t[i]; r->fg[col + i] = fg; }
}

// row y of the browser's screen (pcview_browser asks for each, now and then twice)
// a row cleared; the title bar (blue, PicoAmp's ? and X boxes at the right)
static void row_clear(br_row *r)
{
    memset(r->t, ' ', BR_COLS);
    r->t[BR_COLS] = 0;
    memset(r->fg, P_WHITE, BR_COLS);
    memset(r->bk, 0, BR_COLS);
    r->bg = P_NAVY;
}

static void title_bar(br_row *r, const char *what, const char *right)
{
    r->bg = P_BLUE;
    br_put(r, 1, "PICOTUBE", P_WHITE, 8);
    br_put(r, 12, what, P_WHITE, 60);
    if (right) br_put(r, BOX_Q - 2 - (int)strlen(right), right, P_WHITE, 20);
    memset(r->bk + BOX_Q, P_CYAN, 3);
    br_put(r, BOX_Q + 1, "?", P_NAVY, 1);
    memset(r->bk + BOX_Q + 3, P_RED, 3);
    br_put(r, BOX_Q + 4, "X", P_WHITE, 1);
}

// the help page: all the keys (and the mouse), and the way to the MSX's menu
static const char *const help_txt[] = {
    "\x02THE PLAYER (PICOAMP'S KEYS)",
    "  SPACE  PLAY / PAUSE    S  STOP    N P  NEXT / PREVIOUS    , .  10 S BACK / ON",
    "  + -  VOLUME    M  MUTE    H  SHUFFLE    R  REPEAT    E  EQUALIZER PRESET",
    "  V  SPECTRUM / SCOPE / NONE    X  DARK    B  BACKGROUND    K  COUNT DOWN",
    "  O ESC  THE MOVIES (THE BROWSER)    ?  THIS PAGE    AT A MOVIE'S END: THE NEXT",
#ifdef PICOTUBE_DUAL
    "  A  PICOAMP (THE CARTRIDGE STARTS AGAIN AS PICOAMP; THE MSX RESETS)",
#endif
    "",
    "\x02THE BROWSER",
    "  UP DOWN  THE CURSOR    LEFT RIGHT  A PAGE    ENTER  OPEN / PLAY    BS  BACK, UP",
    "  F  PICOAMP'S NEW MOVIES NOW    D  DELETE (THE CARD, OR THE PC'S RECYCLE BIN)",
    "  ESC  THE PLAYER (THE MOVIE GOES ON)    THE CARD: .. UP TO ITS TOP, ITS FOLDERS",
    "  NETWORK: YOUTUBE (WORDS, A LINK, OR NOTHING: THE PC'S CLIPBOARD),",
    "  THE PC'S SCREEN, THE WIFI TEST",
    "",
    "\x02THE MOUSE (EITHER PORT)",
    "  CLICK: THE BOTTOM ROW, SHF REP EQ VOL, THE VOLUME BLOCKS, THE SEEK BAR",
    "  THE TIME: COUNT DOWN    THE TITLE: THE BROWSER    THE PICTURE: PAUSE",
    "  THE SPECTRUM: V    THE RIGHT BUTTON: THE BROWSER / BACK    ? X: AT THE TOP",
    "  THE BROWSER: CLICK TO CHOOSE, AGAIN TO OPEN",
    "",
    "\x02THE MENU (T HERE, OR THE PLAYER'S X): THE MOVIE STOPS",
    "  W  WATCH THE PC (PICOAMP FOR WINDOWS)    A  THE PC'S ADDRESS",
    "  1  SPEED TEST (EVERY BYTE CHECKED)    2-5  TEST VIDEOS    F ESC  THE PLAYER",
};
static const char *const help_txt2[] = {
    "\x02THE QUALITY OVER THE WIFI (PICOAMP FOR WINDOWS' CONVERTER DECIDES IT)",
    "  THE CARTRIDGE'S WIFI GIVES ABOUT 75 KB A SECOND (THE WIFI TEST SHOWS IT).",
    "  A MOVIE NEEDS ITS SIZE OVER ITS LENGTH: THE BROWSER'S KB/S (GREEN FITS,",
    "  ORANGE STUTTERS). PICOAMP'S Y WINDOW, FOR: AT MOST 64 KB/S (48: A WEAK WIFI):",
    "  IN BUSY SCENES THE PICTURE BEFORE STAYS A MOMENT. THE CARD ONLY: NO LIMIT.",
    "  SCREEN 5 (16 COLOURS) NEEDS ABOUT HALF OF SCREEN 8. SOUND 96 KBIT/S: 12 KB/S.",
    "  ON THE CARD A MOVIE NEEDS NO WIFI AT ALL (PICOAMP'S LIST FOR THE CARD, F HERE).",
    "",
    "\x02YOUTUBE: THE CHOICES IN ITS LIST (FOR THE NEXT MOVIE THE PC MAKES)",
    "  R  THE LIMIT: 64, 48, 32 KB/S OR MAX (THE USB CABLE: MAX AT FIRST)",
    "  V  SCREEN 8 128 X 106, SCREEN 5 128 X 106, SCREEN 5 LARGE 192 X 144",
    "  L  THE LIGHT: -2 (DARKER) TO +3 (LIGHTER)    S  THE SOUND: 96, 64 OR 128 KBIT/S",
    "  N P  THE NEXT / PREVIOUS 15 RESULTS",
    "  IT STARTS WHILE THE PC STILL MAKES IT (NO SEEKING UNTIL IT IS DONE); IT STAYS",
    "  IN PICOAMP'S MOVIE FOLDER (NETWORK, PICOAMP ON THE PC).",
    "",
    "\x02" "DELETING (D)",
    "  ON THE CARD: GONE. ON THE PC: INTO ITS RECYCLE BIN. Y CONFIRMS, ANOTHER KEY NOT.",
    "",
    "\x03PICOTUBE 1.8 - THE MOVIES: PICOAMP FOR WINDOWS (Y), OR TOOLS/PTV_CONVERT.PY",
};

static void help_row(int y, br_row *r)
{
    row_clear(r);
    if (y == 0) { title_bar(r, help_page ? "HELP 2 OF 2: THE QUALITY, YOUTUBE" : "HELP 1 OF 2: THE KEYS", NULL); return; }
    if (y == 25) { br_put(r, 1, "LEFT RIGHT  THE OTHER PAGE     ESC ? X  CLOSE     T  THE MENU", P_GREY_L, 83); return; }
    int k = y - 2;
    int n = help_page ? (int)(sizeof help_txt2 / sizeof *help_txt2) : (int)(sizeof help_txt / sizeof *help_txt);
    if (k < 0 || k >= n) return;
    const char *t = help_page ? help_txt2[k] : help_txt[k];
    uint8_t c = P_WHITE;
    if (*t == 2) { c = P_YELLOW; t++; }
    else if (*t == 3) { c = P_GREEN; t++; }
    br_put(r, 1, t, c, 83);
}

// the WiFi test's page: the PC's answers, KB a second (a bar each second), and
// what a movie needs
#define WT_TOP   6                      // the graph: rows 6-15, 12 KB/s a row (to 120)
static void test_row(int y, br_row *r)
{
    const wt_state_t *w = wt_state();
    char l[BR_COLS + 1];
    uint32_t avg = wt_avg_kbs();
    uint32_t need = seen_ms > 1000u && seen_size ? (uint32_t)((uint64_t)seen_size * 1000u / seen_ms / 1024u) : 0;
    row_clear(r);
    switch (y)
    {
    case 0: title_bar(r, link_usb() ? "SPEED TEST: THE USB CABLE TO THE PC" : "WIFI TEST: TO THE PC", w->running ? "TESTING" : NULL); return;
    case 2:
        snprintf(l, sizeof l, "THE PC  %s  (PICOAMP FOR WINDOWS, ITS MSX LINK ON)", pclink_pc()[0] ? pclink_pc() : "NOT SET");
        br_put(r, 1, l, P_WHITE, 83);
        return;
    case 3:
        if (w->pings) snprintf(l, sizeof l, "ITS ANSWER  BEST %lu MS   AVERAGE %lu MS  (%d OF %d)", (unsigned long)w->ping_best, (unsigned long)(w->ping_sum / (uint32_t)w->pings), w->pings, WT_PINGS);
        else snprintf(l, sizeof l, "ITS ANSWER  ...");
        br_put(r, 1, l, P_WHITE, 83);
        return;
    case 1:
        if (link_usb()) br_put(r, 1, "OVER THE USB CABLE: PICOAMP FOR WINDOWS IS THE CARTRIDGE'S NETWORK", P_GREEN, 83);
        return;
    case 4:
        if (w->secs) snprintf(l, sizeof l, "THE SPEED   NOW %u KB/S   AVERAGE %lu   LOWEST %u   HIGHEST %u   (%d OF %d S)",
                              w->now_kbs, (unsigned long)avg, w->low, w->high, w->secs, WT_SECS);
        else snprintf(l, sizeof l, "THE SPEED   %s", w->pings >= WT_PINGS && w->running ? "STARTING ..." : "...");
        br_put(r, 1, l, P_YELLOW, 83);
        return;
    case 17:
        br_put(r, 1, "MOVIES NEED  THE SOUND 12 KB/S (96 KBIT/S); SCREEN 8 PICTURES 40-120 KB/S, OR MORE", P_GREY_L, 83);
        return;
    case 18:
        if (!need) return;
        snprintf(l, sizeof l, "THE LAST ONE  %.38s: %lu KB IN %lu S = %lu KB/S", seen_name, (unsigned long)(seen_size / 1024u), (unsigned long)(seen_ms / 1000u), (unsigned long)need);
        br_put(r, 1, l, P_WHITE, 83);
        return;
    case 20:
        if (w->err[0]) { br_put(r, 1, w->err, P_ORANGE, 83); return; }
        if (!w->done || !avg) return;
        if (avg < 35) br_put(r, 1, "SLOW: THE SIGNAL? THE CARTRIDGE NEARER THE ROUTER, OR ANOTHER 2.4 GHZ CHANNEL", P_ORANGE, 83);
        else if (need && avg < need + need / 5) br_put(r, 1, "THE LAST MOVIE NEEDS MORE THAN THIS WIFI GIVES: IT WILL STUTTER", P_ORANGE, 83);
        else if (w->low * 2 < avg) br_put(r, 1, "IT COMES IN BURSTS (SECONDS FAR BELOW THE AVERAGE): A WEAK OR BUSY SIGNAL", P_ORANGE, 83);
        else br_put(r, 1, need ? "FINE: THE LAST MOVIE SHOULD PLAY" : "FINE", P_GREEN, 83);
        return;
    case 21:
        if (!w->done || !avg || link_usb()) return;
        br_put(r, 1, "LIGHTER: PICOAMP'S Y, FOR: 64 OR 48 KB/S; SCREEN 5; OR THE MOVIE ON THE CARD", P_GREY_L, 83);
        return;
    case 25:
        br_put(r, 1, "ENTER AGAIN   ESC CLOSE   (A MOVIE OVER THE WIFI STOPS FOR THE TEST)", P_GREY_L, 83);
        return;
    }
    if (y >= WT_TOP && y < WT_TOP + 10)
    {
        // the graph: 12 KB/s a row; the last movie's need a yellow line
        int step = w->high <= 120 ? 12 : (w->high + 99) / 100 * 10;   // (USB: 10 rows to the highest)
        int lvl = (WT_TOP + 9 - y) * step;         // this row: from lvl to lvl + step
        snprintf(l, sizeof l, "%4d", lvl + step);
        if ((y - WT_TOP) % 3 == 0) br_put(r, 0, l, P_GREY, 4);
        for (int i = 0; i < WT_SECS; i++)
        {
            int c = 6 + i * 3;
            if (w->sec[i] > lvl && i < w->secs) { r->bk[c] = r->bk[c + 1] = (uint8_t)(w->sec[i] >= need + need / 5 || !need ? P_GREEN : P_ORANGE); }
        }
        if (need && (int)need > lvl && (int)need <= lvl + step)
            for (int c = 5; c < 6 + WT_SECS * 3; c++) if (!r->bk[c]) br_put(r, c, "-", P_YELLOW, 1);
        return;
    }
    if (y == WT_TOP + 10) br_put(r, 1, "  0  1 SECOND A BAR", P_GREY, 30);
}

static void browser_row(int y, br_row *r)
{
    row_clear(r);
    if (y == 0)
    {
        // the title bar: where it is, and how many
        char n[24];
        int movies = 0;
        for (int i = 0; i < n_ent; i++) if (is_movie(i) || ents[i].kind == 'y') movies++;
        snprintf(n, sizeof n, "%d MOVIE%s", movies, movies == 1 ? "" : "S");
        title_bar(r, path_txt, n);
    }
    else if (y == 1 && level == LV_YT)
    {
        // YouTube: PicoTube's choices for the movie the PC makes
        char l[BR_COLS + 1];
        if (!yo_rate_set) yo_rate = link_usb() ? 3 : 0;
        char rt[16];
        if (yo_rates[yo_rate]) snprintf(rt, sizeof rt, "%d KB/S", yo_rates[yo_rate]); else snprintf(rt, sizeof rt, "MAX");
        snprintf(l, sizeof l, "R LIMIT %s   V %s   L LIGHT %+d   S SOUND %d KBIT/S   N P PAGES",
                 rt, yo_mnames[yo_mode], yo_light, yo_snds[yo_snd]);
        br_put(r, 2, l, P_YELLOW, 82);
    }
    else if (y == 1)
    {
        br_put(r, 2, "NAME", P_GREY, 10);
        br_put(r, 63, "KB/S", P_GREY, 4);
        br_put(r, 69, "LENGTH", P_GREY, 6);
        br_put(r, 81, "SIZE", P_GREY, 4);
    }
    else if (y < 2 + BR_LIST)
    {
        // the list: folders yellow, movies white, their length and size green; the cursor a cyan bar
        int i = top + y - 2;
        if (i >= n_ent) return;
        const ent_t *e = &ents[i];
        bool folder = e->kind != 'm' && e->kind != 'n' && e->kind != 'y', on = i == cur;
        bool plays = !folder && player && (open_ || starting) && play_gen == list_gen && i == play_i;
        char nm[80], d[12] = "", z[16] = "";
        if (folder) snprintf(nm, sizeof nm, "[%s]", e->kind == 'u' ? ".." : e->name);
        else snprintf(nm, sizeof nm, "%s", e->name);
        if (strlen(nm) > 58) { nm[57] = '~'; nm[58] = 0; }
        // KB a second (its size over its length): over the WiFi more than the test gave (or 64) is too much
        char q[8] = "";
        uint8_t qc = P_GREEN;
        if (!folder && e->ms > 1000u && e->size)
        {
            uint32_t need = (uint32_t)((uint64_t)e->size * 1000u / e->ms / 1024u), have = wt_avg_kbs() ? wt_avg_kbs() : link_usb() ? 300 : 70;
            snprintf(q, sizeof q, "%lu", (unsigned long)need);
            qc = e->kind == 'm' ? P_GREY_L : need > have ? P_ORANGE : need > have * 9 / 10 ? P_YELLOW : P_GREEN;
        }
        if (!folder && e->ms) hms(d, sizeof d, e->ms);
        if (!folder && e->size) snprintf(z, sizeof z, "%lu KB", (unsigned long)((e->size + 1023u) / 1024u));
        if (e->kind == 'y') snprintf(z, sizeof z, "%s", making && !strcmp(e->ref, make_id) ? "THE PC.." : "YOUTUBE");
        if (plays) br_put(r, 0, ">", P_GREEN, 1);
        br_put(r, 2, nm, folder ? P_YELLOW : plays ? P_GREEN : P_WHITE, 58);
        br_put(r, 67 - (int)strlen(q), q, qc, 6);
        br_put(r, 75 - (int)strlen(d), d, P_GREEN, 8);
        br_put(r, 85 - (int)strlen(z), z, P_GREEN, 10);
        if (on) { r->bg = P_CYAN; memset(r->fg, P_NAVY, BR_COLS); }
        if (on && !folder && e->kind != 'y') { snprintf(seen_name, sizeof seen_name, "%s", e->name); seen_size = e->size; seen_ms = e->ms; seen = *e; }
        else if (on) seen_ms = 0;
    }
    else if (y == 24 && editing)
    {
        // the search box
        r->bg = P_BLUE;
        char l[BR_COLS + 1];
        snprintf(l, sizeof l, "YOUTUBE: %s_", edit);
        br_put(r, 1, l, P_WHITE, 83);
    }
    else if (y == 25 && editing)
        br_put(r, 1, "WORDS OR A LINK   ENTER: SEARCH (NOTHING: THE LINK ON THE PC'S CLIPBOARD)   ESC", P_GREY_L, 83);
    else if (y == 24)
    {
        // the status line: news, why it failed, else what plays
        if (fetch_busy()) br_put(r, 1, (const char *)pt_status + ST_MSG, P_GREEN, 31);
        else if (status[0]) br_put(r, 1, status, status_bad ? P_ORANGE : P_GREEN, 80);
        else if (!(open_ || starting) && seen_ms > 1000u && seen_size && seen.scr && (level == LV_CARD || seen.note))
        {
            // how it was made (its note): the screen, the sound, the limit, KB a second
            char l[BR_COLS + 1];
            int k = snprintf(l, sizeof l, "SCREEN %u %uX%u", seen.scr, seen.bw, seen.bh);
            if (seen.note)
            {
                uint32_t avg = seen.avg ? seen.avg : (uint32_t)((uint64_t)seen_size * 1000u / seen_ms / 1024u);
                k += snprintf(l + k, sizeof l - (size_t)k, "   SOUND %u KBIT/S   ", seen.snd);
                if (seen.lim) k += snprintf(l + k, sizeof l - (size_t)k, "WIFI LIMIT %u KB/S   ", seen.lim);
                else k += snprintf(l + k, sizeof l - (size_t)k, "NO LIMIT   ");
                snprintf(l + k, sizeof l - (size_t)k, "%lu KB/S ON AVERAGE", (unsigned long)avg);
            }
            else snprintf(l + k, sizeof l - (size_t)k, "   %lu KB/S ON AVERAGE   (AN OLDER MOVIE: NO NOTE)", (unsigned long)((uint64_t)seen_size * 1000u / seen_ms / 1024u));
            br_put(r, 1, l, P_GREEN, 83);
        }
        else if (!(open_ || starting) && seen_ms > 1000u && seen_size && level != LV_CARD)
        {
            // (over the WiFi a movie needs its bytes over its length)
            char l[BR_COLS + 1];
            uint32_t need = (uint32_t)((uint64_t)seen_size * 1000u / seen_ms / 1024u), have = wt_avg_kbs();
            const char *via = link_usb() ? "THE USB CABLE" : "THE WIFI";
            if (have) snprintf(l, sizeof l, "THIS MOVIE NEEDS ABOUT %lu KB/S OVER %s (THE TEST GAVE %lu)", (unsigned long)need, via, (unsigned long)have);
            else snprintf(l, sizeof l, "THIS MOVIE NEEDS ABOUT %lu KB/S OVER %s (THE SPEED TEST: WHAT IT GIVES)", (unsigned long)need, via);
            br_put(r, 1, l, have && have < need + need / 5 ? P_ORANGE : P_GREEN, 83);
        }
        else if (open_ || starting)
        {
            char a[12], b[12], l[100];
            int32_t tm = open_ ? clock_ms() : 0;
            hms(a, sizeof a, (uint32_t)(tm < 0 ? 0 : tm));
            hms(b, sizeof b, total_ms);
            snprintf(l, sizeof l, "%s %s / %s  %.60s", paused ? "PAUSED " : "PLAYING", a, b, title);
            br_put(r, 1, l, P_GREEN, 83);
        }
    }
    else br_put(r, 1, "UP DOWN LEFT RIGHT  ENTER OPEN  BS BACK  ESC THE PLAYER  F PICOAMP'S NEW  ? HELP", P_GREY_L, 83);
}

bool movie_frame(uint8_t *slot, int slot_no, uint32_t now, bool force, int mode)
{
    static uint32_t last;
    if (mode == VM_BROWSE)
    {
        // (now and then too: the time, and a row sent again)
        if (!new_pic && !force && now - last < 120u) return false;
        last = now;
        new_pic = false;
        pcview_browser(slot, slot_no, testing ? test_row : helping ? help_row : browser_row, pt_claims(), mode);
        return true;
    }
    bool player_screen = screen == 8 && mode == VM_PC8;
    // the spectrum moves: then often, else when there is a new picture (or now and then: the time)
    uint32_t every = player_screen && open_ && !paused && viz_mode != UI_VIZ_OFF ? 40u : player_screen ? 150u : 250u;
    if (!new_pic && !force && now - last < every) return false;
    last = now;
    new_pic = false;
    if (player_screen)
    {
        ui_state u;
        player_state(&u, now);
        pcview_player(slot, slot_no, &dec, have_pic && dec.screen == 8, &u, pt_claims(), box_w, box_h, mode);
        return true;
    }

    static uint32_t lost0, lost_t;
    static unsigned lost_s;
    if (now - lost_t >= 1000u) { uint32_t l = pt_lost(); lost_s = l - lost0; lost0 = l; lost_t = now; }
    unsigned shown = pt_fps10(now);
    char head[64], l2[48], bottom[40], a[12], b[12];
    if (is_net)
        snprintf(head, sizeof head, "NET IN%u OUT%u BUF%u%% MSX%uMS", (in_fps10 + 5) / 10, (shown + 5) / 10,
                 (unsigned)(ns_avail() * 100u / NS_RING), (unsigned)((pt_copy_us() + 500u) / 1000u));
    else
        snprintf(head, sizeof head, "SD IN%u OUT%u LOST%u MSX%uMS", (in_fps10 + 5) / 10, (shown + 5) / 10,
                 lost_s, (unsigned)((pt_copy_us() + 500u) / 1000u));
    int32_t t = clock_ms();
    mmss(a, sizeof a, (uint32_t)(t < 0 ? 0 : t));
    mmss(b, sizeof b, total_ms);
    if (ended) snprintf(l2, sizeof l2, "THE END  %s  ESC: BACK", b);
    else snprintf(l2, sizeof l2, "%s %s / %s  VOL %d%s", paused ? "PAUSE" : "PLAY ", a, b, volume, have_snd ? "" : " NO SOUND");
    snprintf(bottom, sizeof bottom, "S%d %dX%d %s BYTES%u%%", screen, dec.w, dec.h, is_net ? "NET" : "SD CARD", pcview_copied_pct());
    const char *lines[5] = { head, title, l2, indexed || !is_net ? "SPC PAUSE  <> 10 S  ^V VOL  ESC" : "SPC PAUSE  ^V VOL  ESC", bottom };
    int scr = mode == VM_PC8 ? 8 : 5;
    bool pic = have_pic && dec.screen == scr;
    int bw = box_w, bh = box_h;
    if (scr != screen) { bw = 128; bh = 106; }
    pcview_frame(slot, slot_no, &dec, pic, lines, pt_claims(), scr, bw, bh, mode);
    return true;
}
