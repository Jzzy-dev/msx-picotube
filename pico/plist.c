// PicoTube - plist.c - playlists on the card, M3U (see plist.h)
//
// Read a line at a time (little memory: the files on core 1's stack, as history.c);
// changed by writing PLIST.NEW beside it and putting that in its place.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "plist.h"
#include "ff.h"

typedef struct { FIL f; char b[128]; UINT at, n; } rd_t;
static bool skipped;

bool pl_skipped(void) { return skipped; }

// a line (without its end); false: no more
static bool r_line(rd_t *r, char *l, size_t n)
{
    size_t k = 0;
    bool any = false;
    for (;;)
    {
        if (r->at == r->n)
        {
            if (f_read(&r->f, r->b, sizeof r->b, &r->n) != FR_OK || !r->n) { r->n = r->at = 0; break; }
            r->at = 0;
        }
        char c = r->b[r->at++];
        any = true;
        if (c == '\n') break;
        if (c != '\r' && k + 1 < n) l[k++] = c;
    }
    l[k] = 0;
    return any;
}

static bool yt_char(char c) { return isalnum((unsigned char)c) || c == '-' || c == '_'; }

// YouTube's id in a link (11 characters), else false
static bool yt_link(const char *s, char *id)
{
    static const char *const at[] = { "youtube.com/watch?", "youtu.be/", "youtube.com/shorts/", "youtube.com/embed/", "youtube.com/live/", "youtube-nocookie.com/embed/" };
    for (int k = 0; k < 6; k++)
    {
        const char *p = strstr(s, at[k]);
        if (!p) continue;
        p += strlen(at[k]);
        if (k == 0)
        {
            const char *v = strstr(p, "v=");
            while (v && v != p && v[-1] != '?' && v[-1] != '&') v = strstr(v + 1, "v=");
            if (!v) return false;
            p = v + 2;
        }
        int n = 0;
        while (n < 11 && yt_char(p[n])) n++;
        if (n < 1 || (n < 11 && yt_char(p[n]))) return false;
        memcpy(id, p, (size_t)n);
        id[n] = 0;
        return true;
    }
    return false;
}

// the list's folder ("0:/PICOTUBE/LISTS")
static void dir_of(const char *path, char *d, size_t n)
{
    snprintf(d, n, "%s", path);
    char *s = strrchr(d, '/');
    if (s) *s = 0;
}

// a card path made plain: '\' as '/', no "." or ".." (in place)
static void tidy(char *p)
{
    for (char *q = p; *q; q++) if (*q == '\\') *q = '/';
    char *root = strchr(p, '/');
    if (!root) return;
    char *o = root;                     // (written up to o)
    for (char *s = root; *s; )
    {
        while (*s == '/') s++;
        if (!*s) break;
        char *e = strchr(s, '/');
        size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l == 1 && s[0] == '.') { s += l; continue; }
        if (l == 2 && s[0] == '.' && s[1] == '.')
        {
            while (o > root && *--o != '/') ;
            s += l;
            continue;
        }
        *o++ = '/';
        memmove(o, s, l);
        o += l;
        s += l;
    }
    if (o == root) *o++ = '/';
    *o = 0;
}

static void base_name(const char *s, char *o, size_t n)
{
    const char *b = strrchr(s, '/');
    b = b ? b + 1 : s;
    snprintf(o, n, "%s", b);
    char *dot = strrchr(o, '.');
    if (dot && dot != o) *dot = 0;
}

// a line's address as an entry (its title and seconds from #EXTINF); false: not one PicoTube plays
static bool to_entry(const char *a, const char *dir, long secs, const char *title, hist_t *h)
{
    memset(h, 0, sizeof *h);
    h->ms = secs > 0 ? (uint32_t)secs * 1000u : 0;
    char id[12];
    if (!strncasecmp(a, "pc:", 3))
    {
        h->kind = 'p';
        snprintf(h->ref, sizeof h->ref, "%s", a + 3);
        for (char *q = h->ref; *q; q++) if (*q == '\\') *q = '/';
        if (!h->ref[0]) return false;
    }
    else if (!strncasecmp(a, "http://", 7) || !strncasecmp(a, "https://", 8))
    {
        if (yt_link(a, id)) { h->kind = 'y'; snprintf(h->ref, sizeof h->ref, "%s", id); }
        else
        {
            if (strlen(a) >= sizeof h->ref) return false;
            h->kind = 'u';
            snprintf(h->ref, sizeof h->ref, "%s", a);
        }
    }
    else
    {
        // the card: "0:/..." ("1:" another partition), "/..." the list's partition, else beside the list
        char p[200];
        if (a[0] >= '0' && a[0] <= '3' && a[1] == ':') snprintf(p, sizeof p, "%s", a);
        else if (isalpha((unsigned char)a[0]) && a[1] == ':') return false;    // (the PC's C:\...)
        else if (a[0] == '/' || a[0] == '\\')
        {
            if (a[1] == '/' || a[1] == '\\') return false;                     // (\\SERVER\...)
            snprintf(p, sizeof p, "%c:%s", dir[0], a);
        }
        else snprintf(p, sizeof p, "%s/%s", dir, a);
        tidy(p);
        size_t l = strlen(p);
        if (l < 5 || strcasecmp(p + l - 4, ".ptv") || l >= sizeof h->ref) return false;
        h->kind = 'm';
        snprintf(h->ref, sizeof h->ref, "%s", p);
    }
    if (title && title[0]) snprintf(h->name, sizeof h->name, "%s", title);
    else if (h->kind == 'y') snprintf(h->name, sizeof h->name, "YouTube %s", h->ref);
    else base_name(h->ref, h->name, sizeof h->name);
    for (char *q = h->name; *q; q++) if (*q == '\t' || (unsigned char)*q < 0x20) *q = ' ';
    return true;
}

// the entries one by one: fn(h, i) false stops; returns how many
typedef bool (*each_fn)(const hist_t *h, int i, void *u);
static int each(const char *path, each_fn fn, void *u)
{
    rd_t r;
    r.at = r.n = 0;
    skipped = false;
    if (f_open(&r.f, path, FA_READ) != FR_OK) return 0;
    char dir[100], l[300], title[64] = "";
    dir_of(path, dir, sizeof dir);
    long secs = -1;
    int n = 0;
    bool first = true;
    hist_t h;
    while (r_line(&r, l, sizeof l))
    {
        char *s = l;
        if (first && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;   // (UTF-8's mark)
        first = false;
        while (*s == ' ' || *s == '\t') s++;
        size_t k = strlen(s);
        while (k && (s[k - 1] == ' ' || s[k - 1] == '\t')) s[--k] = 0;
        if (!*s) continue;
        if (*s == '#')
        {
            if (!strncasecmp(s, "#EXTINF:", 8))
            {
                char *c = strchr(s + 8, ',');
                secs = strtol(s + 8, NULL, 10);
                snprintf(title, sizeof title, "%s", c ? c + 1 : "");
            }
            continue;
        }
        bool ok = to_entry(s, dir, secs, title, &h);
        secs = -1;
        title[0] = 0;
        if (!ok) { skipped = true; continue; }
        if (fn && !fn(&h, n, u)) { n++; break; }
        n++;
    }
    f_close(&r.f);
    return n;
}

typedef struct { int from, count; hist_fn fn; void *u; } list_u;
static bool list_one(const hist_t *h, int i, void *u)
{
    list_u *x = u;
    if (i >= x->from && i < x->from + x->count && x->fn) x->fn(h, i, x->u);
    return true;
}

int pl_list(const char *path, int from, int count, hist_fn fn, void *u)
{
    list_u x = { from, count, fn, u };
    return each(path, list_one, &x);
}

typedef struct { int i; hist_t *h; bool got; } get_u;
static bool get_one(const hist_t *h, int i, void *u)
{
    get_u *x = u;
    if (i != x->i) return true;
    *x->h = *h;
    x->got = true;
    return false;
}

bool pl_get(const char *path, int i, hist_t *h)
{
    get_u x = { i, h, false };
    each(path, get_one, &x);
    return x.got;
}

// ---- writing
static bool w_str(FIL *f, const char *s)
{
    UINT bw, n = (UINT)strlen(s);
    return f_write(f, s, n, &bw) == FR_OK && bw == n;
}

static bool w_entry(FIL *f, const hist_t *h)
{
    char l[320];
    long secs = h->ms ? (long)((h->ms + 500u) / 1000u) : -1;
    int n;
    switch (h->kind)
    {
    case 'm':
        if (h->ref[0] == '0' && h->ref[1] == ':') n = snprintf(l, sizeof l, "#EXTINF:%ld,%s\n%s\n", secs, h->name, h->ref + 2);
        else n = snprintf(l, sizeof l, "#EXTINF:%ld,%s\n%s\n", secs, h->name, h->ref);
        break;
    case 'p': n = snprintf(l, sizeof l, "#EXTINF:%ld,%s\npc:%s\n", secs, h->name, h->ref); break;
    case 'y': n = snprintf(l, sizeof l, "#EXTINF:%ld,%s\nhttps://www.youtube.com/watch?v=%s\n", secs, h->name, h->ref); break;
    case 'u': n = snprintf(l, sizeof l, "#EXTINF:%ld,%s\n%s\n", secs, h->name, h->ref); break;
    default: return true;
    }
    return n > 0 && n < (int)sizeof l && w_str(f, l);
}

static void mkdirs(const char *path)
{
    f_mkdir("0:/PICOTUBE");
    if (!strncmp(path, PL_DIR "/", sizeof PL_DIR)) f_mkdir(PL_DIR);
}

bool pl_add(const char *path, const hist_t *h)
{
    if (!h->ref[0] || strchr(h->ref, '\n')) return false;
    if (pl_list(path, 0, 0, NULL, NULL) >= PL_MAX) return false;
    mkdirs(path);
    FIL f;
    if (f_open(&f, path, FA_READ | FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) return false;
    FSIZE_t at = f_size(&f);
    bool ok = true;
    if (at == 0) ok = w_str(&f, "#EXTM3U\n");
    else
    {
        // (a list whose last line has no end: ended first)
        char c = '\n';
        UINT br;
        if (f_lseek(&f, at - 1) == FR_OK) f_read(&f, &c, 1, &br);
        ok = f_lseek(&f, at) == FR_OK && (c == '\n' || w_str(&f, "\n"));
    }
    ok = ok && w_entry(&f, h);
    f_close(&f);
    return ok;
}

// the list written anew (PLIST.NEW beside it): what fn(h, i) gives for each, then put in its place
typedef struct { FIL *w; bool ok; int i, j; hist_t held; bool holding; char mode; } rw_u;
static bool rw_one(const hist_t *h, int i, void *u)
{
    rw_u *x = u;
    if (!x->ok) return false;
    if (x->mode == 'r') { if (i != x->i) x->ok = w_entry(x->w, h); return true; }     // remove i
    if (x->mode == 'p') { if (i) x->ok = w_entry(x->w, h); return true; }               // pop the first
    // 'v': i and i + 1 change places
    if (i == x->i) { x->held = *h; x->holding = true; return true; }
    x->ok = w_entry(x->w, h);
    if (x->holding) { x->ok = x->ok && w_entry(x->w, &x->held); x->holding = false; }
    return true;
}

static bool rewrite(const char *path, rw_u *x)
{
    char nw[110];
    dir_of(path, nw, sizeof nw - 12);
    strcat(nw, "/PLIST.NEW");
    FIL w;
    if (f_open(&w, nw, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    x->w = &w;
    x->ok = w_str(&w, "#EXTM3U\n");
    each(path, rw_one, x);
    if (x->holding) x->ok = x->ok && w_entry(&w, &x->held);     // (moved down past the end: as it was)
    f_close(&w);
    if (!x->ok) { f_unlink(nw); return false; }
    f_unlink(path);
    return f_rename(nw, path) == FR_OK;
}

bool pl_remove(const char *path, int i)
{
    if (i < 0 || i >= pl_list(path, 0, 0, NULL, NULL)) return false;
    rw_u x = { 0 };
    x.mode = 'r';
    x.i = i;
    return rewrite(path, &x);
}

bool pl_move(const char *path, int i, int dir)
{
    int n = pl_list(path, 0, 0, NULL, NULL), j = dir < 0 ? i - 1 : i;      // (j and j + 1 change places)
    if (j < 0 || j + 1 >= n) return false;
    rw_u x = { 0 };
    x.mode = 'v';
    x.i = j;
    return rewrite(path, &x);
}

bool pl_pop(const char *path, hist_t *h)
{
    if (!pl_get(path, 0, h)) return false;
    rw_u x = { 0 };
    x.mode = 'p';
    if (!rewrite(path, &x)) return false;
    if (!pl_list(path, 0, 0, NULL, NULL)) f_unlink(path);      // (empty: gone)
    return true;
}

bool pl_copy(const char *from, const char *to)
{
    FIL a, b;
    mkdirs(to);
    if (f_open(&a, from, FA_READ) != FR_OK) return false;
    if (f_open(&b, to, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { f_close(&a); return false; }
    char buf[128];
    UINT br, bw;
    bool ok = true;
    while (ok && f_read(&a, buf, sizeof buf, &br) == FR_OK && br) ok = f_write(&b, buf, br, &bw) == FR_OK && bw == br;
    f_close(&a);
    f_close(&b);
    if (!ok) f_unlink(to);
    return ok;
}

bool pl_create(const char *path)
{
    FIL f;
    mkdirs(path);
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    bool ok = w_str(&f, "#EXTM3U\n");
    f_close(&f);
    return ok;
}

bool pl_delete(const char *path)
{
    FRESULT r = f_unlink(path);
    return r == FR_OK || r == FR_NO_FILE;
}

static bool is_list(const char *nm)
{
    size_t n = strlen(nm);
    return (n > 4 && !strcasecmp(nm + n - 4, ".m3u")) || (n > 5 && !strcasecmp(nm + n - 5, ".m3u8"));
}

const char *pl_name(const char *path, char *o, size_t n)
{
    const char *b = strrchr(path, '/');
    snprintf(o, n, "%s", b ? b + 1 : path);
    char *dot = strrchr(o, '.');
    if (dot && dot != o && is_list(o)) *dot = 0;
    return o;
}

int pl_lists(void (*fn)(const char *name, const char *path, void *u), void *u)
{
    DIR d;
    FILINFO fi;
    int n = 0;
    if (f_opendir(&d, PL_DIR) != FR_OK) return 0;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0])
    {
        if ((fi.fattrib & (AM_DIR | AM_HID)) || !is_list(fi.fname)) continue;
        char p[120], nm[64];
        snprintf(p, sizeof p, "%s/%s", PL_DIR, fi.fname);
        if (fn) fn(pl_name(p, nm, sizeof nm), p, u);
        n++;
    }
    f_closedir(&d);
    return n;
}

bool pl_path(const char *name, char *path, size_t n)
{
    char c[40];
    size_t k = 0;
    for (const char *s = name; *s && k + 1 < sizeof c; s++)
    {
        unsigned char ch = (unsigned char)*s;
        if (ch < 0x20 || strchr("\\/:*?\"<>|", ch)) ch = '_';
        if (ch == ' ' && !k) continue;
        c[k++] = (char)ch;
    }
    while (k && (c[k - 1] == ' ' || c[k - 1] == '.')) k--;
    c[k] = 0;
    if (!k) return false;
    snprintf(path, n, "%s/%s.M3U", PL_DIR, c);
    return true;
}
