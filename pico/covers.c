// PicoTube - covers.c - YouTube videos as covers (see covers.h)
//
// SCREEN 8, 256 x 212:
//   y   0-9    the title bar (PICOTUBE, COVERS 1-9 / 15)
//   y  12-203  3 x 3 cells of 84 x 64: the cover (80 x 45, YouTube's thumbnail
//              as the PC makes it), under it two lines of the title (13
//              characters each); the chosen one's lines in cyan
//   y 204-211  the keys, or a word about what happened
// Everything lives in the player's picture memory (pcview_scratch) meanwhile.
#include <stdio.h>
#include <string.h>
#include "covers.h"
#include "pcview.h"
#include "pclink.h"
#include "media.h"
#include "net/web.h"

#define CW 80
#define CH 45
#define PER 9
#define C_NAVY    0x01
#define C_BLUE    0x4B
#define C_CYAN    0xCF
#define C_WHITE   0xFF
#define C_YELLOW  0xFC
#define C_GREY_D  0x49
#define C_GREY_L  0xB7
#define C_RED     0x1C

typedef struct
{
    uint8_t   px[PER][CW * CH];
    char      name[PER][64], id[PER][24];
    bool      fav[PER];
    char      len[PER][14];               // its length ("4:05"), "": not known
    pv_rows_t rows;
} mem_t;

static mem_t *M;
static bool on, dirty, fetching, want;
static int count, sel, page_at = -1, got;
static cov_item_fn item;
static char word[72];
static web_t *wp;

bool cov_on(void) { return on; }

static bool body(web_t *w, const uint8_t *p, size_t n)
{
    (void)w;
    size_t cap = sizeof M->px;
    if ((size_t)got >= cap) return true;
    if (n > cap - (size_t)got) n = cap - (size_t)got;
    int before = got / (CW * CH);
    memcpy((uint8_t *)M->px + got, p, n);
    got += (int)n;
    if (got / (CW * CH) != before) dirty = true;        // (a cover more: drawn)
    return false;
}

static void done(web_t *w, bool ok)
{
    (void)w;
    fetching = false;
    if (!ok && !want && got < (int)sizeof M->px) snprintf(word, sizeof word, "NO COVERS FROM THE PC");
    dirty = true;
}

// the page's titles and ids (item), and its covers asked for (cov_poll sends it)
static void load_page(void)
{
    int first = sel / PER * PER;
    if (first == page_at) return;
    page_at = first;
    got = 0;
    memset(M->px, C_GREY_D, sizeof M->px);
    for (int i = 0; i < PER; i++)
    {
        M->name[i][0] = M->id[i][0] = 0;
        M->fav[i] = false;
        M->len[i][0] = 0;
        const char *id, *nm;
        bool fav;
        uint32_t ms = 0;
        if (first + i < count && item(first + i, &id, &nm, &fav, &ms))
        {
            uint32_t s = ms / 1000u;
            if (s >= 3600u) snprintf(M->len[i], sizeof M->len[i], "%u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u), (unsigned)(s % 60u));
            else if (s) snprintf(M->len[i], sizeof M->len[i], "%u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
            snprintf(M->id[i], sizeof M->id[i], "%s", id);
            snprintf(M->name[i], sizeof M->name[i], "%s", nm);
            M->fav[i] = fav;
        }
    }
    if (fetching && wp) web_abort(wp);
    want = true;
    dirty = true;
}

bool cov_open(int n, int at, cov_item_fn fn)
{
    size_t cap;
    if (n <= 0) return false;
    uint8_t *s = pcview_scratch(&cap);
    if (cap < sizeof(mem_t)) { pcview_scratch_end(); return false; }
    M = (mem_t *)s;
    memset(&M->rows, 0, sizeof M->rows);
    on = true;
    count = n;
    item = fn;
    sel = at < 0 ? 0 : at >= n ? n - 1 : at;
    page_at = -1;
    word[0] = 0;
    load_page();
    return true;
}

void cov_close(void)
{
    if (!on) return;
    if (fetching && wp) web_abort(wp);
    fetching = want = false;
    on = false;
    M = NULL;
    pcview_scratch_end();
}

int cov_sel(void) { return sel; }

void cov_refresh(void)
{
    // (a favourite on / off: the marks again)
    if (!on) return;
    int first = page_at;
    for (int i = 0; i < PER; i++)
    {
        const char *id, *nm;
        bool fav;
        uint32_t ms; if (first + i < count && item(first + i, &id, &nm, &fav, &ms)) M->fav[i] = fav;
    }
    dirty = true;
}

void cov_word(const char *w) { snprintf(word, sizeof word, "%s", w); dirty = true; }

void cov_poll(void)
{
    if (!on) return;
    if (fetching && wp) web_poll(wp);
    if (!want || fetching) return;
    if (!wp) wp = media_web();
    if (!wp || web_busy(wp) || !pclink_pc()[0]) return;     // (the PC is asked something else: soon)
    char url[400];
    int k = snprintf(url, sizeof url, "http://%s/movies/yt/thumbs?w=%d&h=%d&ids=", pclink_pc(), CW, CH);
    for (int i = 0; i < PER && M->id[i][0] && k < (int)sizeof url - 30; i++)
        k += snprintf(url + k, sizeof url - (size_t)k, "%s%s", i ? "%2C" : "", M->id[i]);
    want = false;
    got = 0;
    if (!M->id[0][0]) return;
    if (web_start(wp, url, NULL, 0, body, done, false)) fetching = true;
    else want = true;
}

bool cov_changed(void) { bool d = dirty; dirty = false; return d; }

int cov_key(int k)
{
    int was = sel;
    switch (k)
    {
    case 0x1C: if (sel + 1 < count) sel++; break;               // right
    case 0x1D: if (sel > 0) sel--; break;                       // left
    case 0x1E: if (sel >= 3) sel -= 3; break;                   // up
    case 0x1F: sel = sel + 3 < count ? sel + 3 : sel / PER * PER + PER < count ? count - 1 : sel; break;   // down
    case 'N': if (sel / PER * PER + PER < count) sel = sel / PER * PER + PER; break;
    case 'P': if (sel >= PER) sel = sel / PER * PER - PER; break;
    case 0x0D: return COV_PLAY;
    case '*': case '8': return COV_FAV;
    case 'G': return COV_KEEP;
    case 'C': case 0x1B: case 0x08: return COV_CLOSE;
    default: return COV_NONE;
    }
    if (sel != was)
    {
        word[0] = 0;
        load_page();
        dirty = true;
    }
    return COV_NONE;
}

int cov_click(int x, int y)
{
    if (y < 12 || y >= 204 || x < 4) return COV_NONE;
    int r = (y - 12) / 64, c = (x - 4) / 84, i = page_at + r * 3 + c;
    if (r > 2 || c > 2 || i >= count) return COV_NONE;
    if (i == sel) return COV_PLAY;                      // (again: play it)
    sel = i;
    word[0] = 0;
    dirty = true;
    return COV_NONE;
}

// a title in two lines of LN characters (4 pixels each; at a space when there is one)
#define LN 20
static void lines(const char *s, char a[LN + 1], char b[LN + 1])
{
    int n = (int)strlen(s), cut = n <= LN ? n : LN;
    if (n > LN) for (int i = LN; i > LN / 2; i--) if (s[i] == ' ') { cut = i; break; }
    snprintf(a, LN + 1, "%.*s", cut, s);
    while (s[cut] == ' ') cut++;
    snprintf(b, LN + 1, "%s", s + cut);
    if ((int)strlen(s + cut) > LN) b[LN - 1] = '~';
}

static void row(int y, uint8_t *o)
{
    memset(o, C_NAVY, 256);
    if (y < 10)
    {
        memset(o, C_BLUE, 256);
        if (y >= 1 && y <= 8)
        {
            char t[40];
            int first = sel / PER * PER, last = first + PER < count ? first + PER : count;
            snprintf(t, sizeof t, "COVERS %d-%d / %d", first + 1, last, count);
            pcview_text(o, 0, y - 1, "PICOTUBE", C_WHITE, 8);
            pcview_text(o, 88, y - 1, t, C_WHITE, 8);
        }
        return;
    }
    if (y >= 204)
    {
        if (y > 211) return;
        // (the narrow letters: 63 a line)
        const char *t = word[0] ? word : "ENTER PLAY * FAV G KEEP U UP NEXT I PLAYLIST N P PAGES C BACK";
        pcview_text(o, 2, y - 205, t, word[0] ? C_YELLOW : C_GREY_L, 4);
        return;
    }
    int r = (y - 12) / 64, in = (y - 12) % 64;
    if (y < 12 || r > 2) return;
    for (int c = 0; c < 3; c++)
    {
        int i = r * 3 + c, x = 4 + c * 84;
        if (page_at + i >= count || !M->id[i][0]) continue;
        bool chosen = page_at + i == sel;
        if (in < CH)
        {
            bool have = got >= (i + 1) * CW * CH;
            if (have)
            {
                memcpy(o + x, M->px[i] + in * CW, CW);
                if (in >= CH - 8 && M->len[i][0])
                {
                    // its length at the bottom right, white on black (YouTube's way)
                    int w = (int)strlen(M->len[i]) * 4 + 1, lx = x + CW - w;
                    memset(o + lx - 1, 0x00, (size_t)w + 1);
                    pcview_text(o, lx, in - (CH - 8), M->len[i], C_WHITE, 4);
                }
            }
            else
            {
                memset(o + x, C_GREY_D, CW);
                if (in >= 19 && in < 27) pcview_text(o, x + 31, in - 19, "...", C_GREY_L, 6);
            }
        }
        else if (in >= 46 && in < 62)
        {
            char a[LN + 1], b[LN + 1], t[LN + 3];
            lines(M->name[i], a, b);
            if (chosen) memset(o + x - 2, C_CYAN, CW + 4);
            uint8_t fg = chosen ? C_NAVY : C_WHITE;
            int ln = in < 54 ? 0 : 1, rr = (in - 46) % 8;
            if (ln == 0 && M->fav[i]) { snprintf(t, sizeof t, "*%s", a); a[0] = 0; }
            pcview_text(o, x, rr, ln ? b : M->fav[i] ? t : a, ln ? (chosen ? C_NAVY : C_GREY_L) : fg, 4);
        }
    }
}

int cov_frame(uint8_t *slot, int slot_no, uint32_t claims, int mode)
{
    if (!on) return 0;
    return pcview_rows8(slot, slot_no, row, C_NAVY, &M->rows, claims, mode);
}
