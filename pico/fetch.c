// PicoTube - fetch.c - movies from PicoAmp for Windows to the card's /MOVIES
//
// PicoAmp's movie window (Y) puts converted movies in its outbox. On F (the
// card's movies) the cartridge first asks the PC (the address set with A)
// for its outbox and fetches what the card lacks, then lists the card:
//   GET /movies/outbox            "<size> TAB <name>" a line
//   GET /movies/get?f=NAME&o=N    the file from byte N
//   GET /movies/done?f=NAME       the card has it (it leaves the outbox)
// A file is written as NAME.part and renamed when whole; a .part left by a
// stop (ESC) or a lost link goes on from where it ended next time.
// While it works ST_MSG says how far it is (ST_MSGSEQ counts the news); the
// MSX shows it on the line it waits on.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "fetch.h"
#include "net/link.h"
#include "pclink.h"
#include "proto.h"
#include "net/web.h"

uint32_t plat_ms(void);

#define OUTBOX_WAIT  6000u          // ms: PicoAmp off, or not this PC: the card's list
#define MAX_FILES    24

enum { F_IDLE, F_OUTBOX, F_FILE, F_DONE_ASK };

#include "media.h"
#define w (*wp)
static web_t *wp;
static bool w_ok;
static int state = F_IDLE;
static void (*then)(void);
static uint32_t t_start;
static char box[2048];
static size_t box_len;
static struct { char name[64]; uint32_t size; } files[MAX_FILES];
static int n_files, cur;
static FIL fo;
static bool fo_open, write_err;
static uint32_t got, t_file, got0, last_news, file_sw;
static int retries;
static char path[96], part[104];

static void news(const char *fmt, ...)
{
    char m[40];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    // padded: the line on the MSX is written over
    size_t n = strlen(m);
    while (n < 31) m[n++] = ' ';
    m[31] = 0;
    pt_status_str(ST_MSG, m, 32);
    pt_status[ST_MSGSEQ]++;
}

static void finish(void)
{
    if (fo_open) { f_close(&fo); fo_open = false; }
    state = F_IDLE;
    void (*t)(void) = then;
    then = NULL;
    if (t) t();
}

static void next_file(void);

// ---------------------------------------------------------------- the outbox
static bool box_body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    if (box_len + n >= sizeof box) n = sizeof box - 1 - box_len;
    memcpy(box + box_len, p, n);
    box_len += n;
    box[box_len] = 0;
    return false;
}

static void box_done(web_t *ww, bool ok)
{
    (void)ww;
    if (state != F_OUTBOX) return;
    n_files = 0;
    if (ok && web_http(&w) == 200)
        for (char *l = box; *l && n_files < MAX_FILES; )
        {
            char *e = strchr(l, '\n');
            if (e) *e = 0;
            char *tab = strchr(l, '\t');
            if (tab && tab[1] && strlen(tab + 1) < sizeof files[0].name && !strchr(tab + 1, '/') && !strchr(tab + 1, '\\'))
            {
                files[n_files].size = (uint32_t)strtoul(l, NULL, 10);
                snprintf(files[n_files].name, sizeof files[0].name, "%s", tab + 1);
                size_t k = strlen(files[n_files].name);
                if (k && files[n_files].name[k - 1] == '\r') files[n_files].name[k - 1] = 0;
                n_files++;
            }
            if (!e) break;
            l = e + 1;
        }
    if (!n_files) { finish(); return; }
    f_mkdir("0:/MOVIES");
    cur = -1;
    next_file();
}

// ---------------------------------------------------------------- a file
static void ask_done(void)
{
    char url[200], e[150];
    if (!web_escape(e, sizeof e, files[cur].name)) { next_file(); return; }
    snprintf(url, sizeof url, "http://%s/movies/done?f=%s", pclink_pc(), e);
    state = F_DONE_ASK;
    extern void fetch_done_cb(web_t *, bool);
    if (!web_start(&w, url, NULL, 0, box_body, fetch_done_cb, false)) next_file();
}
void fetch_done_cb(web_t *ww, bool ok) { (void)ww; (void)ok; if (state == F_DONE_ASK) next_file(); }

static bool file_body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    if (!fo_open || write_err) return true;
    UINT bw = 0;
    if (f_write(&fo, p, (UINT)n, &bw) != FR_OK || bw != n) { write_err = true; return true; }
    got += (uint32_t)n;
    uint32_t now = plat_ms();
    if (now - last_news >= 500u)
    {
        last_news = now;
        unsigned kbs = now - t_file ? (unsigned)((uint64_t)(got - got0) * 1000u / (now - t_file) / 1024u) : 0;
        news("%.13s %u%% %uKB/S %s", files[cur].name, files[cur].size ? (unsigned)((uint64_t)got * 100 / files[cur].size) : 0, kbs, link_usb() ? "USB" : "WIFI");
    }
    return false;
}

static void file_done(web_t *ww, bool ok)
{
    (void)ww;
    if (state != F_FILE) return;
    f_close(&fo);
    fo_open = false;
    if (write_err) { news("%.20s: CARD FULL?", files[cur].name); finish(); return; }
    if (got != files[cur].size && link_switches != file_sw && retries < 3)
    {
        // the network changed under it (the USB cable came or went): on, from where it was
        retries++;
        cur--;
        next_file();
        return;
    }
    if (got != files[cur].size)
    {
        // the link was lost (or ESC): the .part stays for next time
        news("%.24s STOPPED", files[cur].name);
        finish();
        return;
    }
    f_unlink(path);
    if (f_rename(part, path) != FR_OK) { news("%.20s: NOT SAVED", files[cur].name); finish(); return; }
    (void)ok;
    ask_done();
}

static void next_file(void)
{
    char url[200], e[150];
    for (;;)
    {
        if (++cur >= n_files) { finish(); return; }
        snprintf(path, sizeof path, "0:/MOVIES/%s", files[cur].name);
        snprintf(part, sizeof part, "%s.part", path);
        FILINFO fi;
        if (f_stat(path, &fi) == FR_OK && fi.fsize == files[cur].size) { ask_done(); return; }   // already there
        if (!web_escape(e, sizeof e, files[cur].name)) continue;
        if (f_open(&fo, part, FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) { news("%.20s: CARD?", files[cur].name); finish(); return; }
        fo_open = true;
        got = (uint32_t)f_size(&fo);
        if (got > files[cur].size) { f_lseek(&fo, 0); f_truncate(&fo); got = 0; }
        f_lseek(&fo, got);
        got0 = got;
        file_sw = link_switches;
        write_err = false;
        t_file = last_news = plat_ms();
        news("%.17s %u%% %uKB/S", files[cur].name, files[cur].size ? (unsigned)((uint64_t)got * 100 / files[cur].size) : 0, 0);
        snprintf(url, sizeof url, "http://%s/movies/get?f=%s&o=%lu", pclink_pc(), e, (unsigned long)got);
        state = F_FILE;
        if (got == files[cur].size) { file_done(&w, true); return; }
        if (!web_start(&w, url, NULL, 0, file_body, file_done, true)) { f_close(&fo); fo_open = false; finish(); }
        return;
    }
}

// ---------------------------------------------------------------- outside
bool fetch_start(void (*after)(void))
{
    then = after;
    retries = 0;
    if (!pclink_pc()[0] || !pclink_net()) return false;
    if (!wp) wp = media_web();
    w_ok = wp != NULL;
    if (!w_ok) return false;
    if (web_busy(&w)) web_abort(&w);
    box_len = 0;
    box[0] = 0;
    char url[96];
    snprintf(url, sizeof url, "http://%s/movies/outbox", pclink_pc());
    state = F_OUTBOX;
    t_start = plat_ms();
    news("ASKING PICOAMP ...");
    if (!web_start(&w, url, NULL, 0, box_body, box_done, false)) { state = F_IDLE; return false; }
    return true;
}

bool fetch_busy(void) { return state != F_IDLE; }

void fetch_stop(void)
{
    if (state == F_IDLE) return;
    then = NULL;
    int s = state;
    state = F_IDLE;
    if (web_busy(&w)) web_abort(&w);
    if (fo_open) { f_close(&fo); fo_open = false; }
    (void)s;
}

void fetch_poll(uint32_t now)
{
    if (!w_ok) return;
    web_poll(&w);
    if (state == F_OUTBOX && now - t_start > OUTBOX_WAIT)
    {
        // no PicoAmp there: the card's movies as they are
        state = F_IDLE;
        web_abort(&w);
        void (*t)(void) = then;
        then = NULL;
        if (t) t();
    }
}
