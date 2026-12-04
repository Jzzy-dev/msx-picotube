// PicoTube - history.c - what was played, newest first (see history.h)
//
// 0:/PICOTUBE/HISTORY.TXT, a line a movie: KIND TAB FLAGS TAB MS TAB REF TAB NAME.
// Changed by copying it to HISTORY.NEW (one line at a time: little memory) and
// putting that in its place.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "history.h"
#include "ff.h"

#define H_DIR   "0:/PICOTUBE"

// the list in use (hist_select): the history or the favourites, the same way
static const char *H_FILE = H_DIR "/HISTORY.TXT", *H_NEW = H_DIR "/HISTORY.NEW";
static int h_max = HIST_MAX;

void hist_select(int which)
{
    if (which == HIST_FAVS) { H_FILE = H_DIR "/FAVS.TXT"; H_NEW = H_DIR "/FAVS.NEW"; h_max = FAVS_MAX; }
    else { H_FILE = H_DIR "/HISTORY.TXT"; H_NEW = H_DIR "/HISTORY.NEW"; h_max = HIST_MAX; }
}

// (the files on core 1's stack, which is roomy: the heap is not)
typedef struct { FIL f; char b[128]; UINT at, n; } rd_t;

static bool r_open(rd_t *r)
{
    r->at = r->n = 0;
    return f_open(&r->f, H_FILE, FA_READ) == FR_OK;
}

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

static bool parse(char *l, hist_t *h)
{
    // KIND FLAGS MS REF NAME (TABs)
    char *f[5];
    int i = 0;
    f[i++] = l;
    for (char *p = l; *p && i < 5; p++) if (*p == '\t') { *p = 0; f[i++] = p + 1; }
    if (i < 5 || !f[0][0] || !f[3][0]) return false;
    h->kind = f[0][0];
    h->kept = strchr(f[1], 'k') != NULL;
    h->ms = (uint32_t)strtoul(f[2], NULL, 10);
    snprintf(h->ref, sizeof h->ref, "%s", f[3]);
    snprintf(h->name, sizeof h->name, "%s", f[4]);
    return true;
}

static bool w_open(FIL *wf)
{
    f_mkdir(H_DIR);
    return f_open(wf, H_NEW, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
}

static bool w_put(FIL *wf, const hist_t *h)
{
    char l[300];
    int n = snprintf(l, sizeof l, "%c\t%s\t%lu\t%s\t%s\n", h->kind, h->kept ? "k" : "-", (unsigned long)h->ms, h->ref, h->name);
    UINT bw;
    return n > 0 && n < (int)sizeof l && f_write(wf, l, (UINT)n, &bw) == FR_OK && bw == (UINT)n;
}

static bool w_done(FIL *wf, bool ok)
{
    f_close(wf);
    if (!ok) { f_unlink(H_NEW); return false; }
    f_unlink(H_FILE);
    return f_rename(H_NEW, H_FILE) == FR_OK;
}

// the copy, line by line: keep(h, i) false drops a line; first (or NULL) goes on top
static bool rewrite(const hist_t *first, bool (*keep)(hist_t *h, int i, void *u), void *u)
{
    FIL wf;
    rd_t r;
    if (!w_open(&wf)) return false;
    bool ok = true;
    int n = 0;
    if (first) { ok = w_put(&wf, first); n++; }
    if (r_open(&r))
    {
        char l[300];
        hist_t h;
        for (int i = 0; ok && r_line(&r, l, sizeof l); )
        {
            if (!parse(l, &h)) continue;
            if (keep && !keep(&h, i++, u)) continue;
            if (n >= h_max) break;
            ok = w_put(&wf, &h);
            n++;
        }
        f_close(&r.f);
    }
    return w_done(&wf, ok);
}

static bool same(const hist_t *h, char kind, const char *ref) { return h->kind == kind && !strcmp(h->ref, ref); }

// ---- hist_note: on top (an earlier line of it goes; it stays kept)
typedef struct { const hist_t *top; bool kept; } note_u;
static bool note_keep(hist_t *h, int i, void *u)
{
    (void)i;
    note_u *x = u;
    if (same(h, x->top->kind, x->top->ref)) { if (h->kept) x->kept = true; return false; }
    return true;
}

static bool scan_kept(char kind, const char *ref)
{
    bool k = false;
    rd_t r;
    if (!r_open(&r)) return false;
    char l[300];
    hist_t h;
    while (r_line(&r, l, sizeof l)) if (parse(l, &h) && same(&h, kind, ref) && h.kept) { k = true; break; }
    f_close(&r.f);
    return k;
}

bool hist_note(char kind, const char *ref, const char *name, uint32_t ms)
{
    if (!ref[0] || strchr(ref, '\t') || strchr(ref, '\n')) return false;
    hist_t t;
    memset(&t, 0, sizeof t);
    t.kind = kind;
    t.ms = ms;
    snprintf(t.ref, sizeof t.ref, "%s", ref);
    snprintf(t.name, sizeof t.name, "%s", name);
    for (char *p = t.name; *p; p++) if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
    t.kept = scan_kept(kind, ref);
    note_u u = { &t, false };
    return rewrite(&t, note_keep, &u);
}

// ---- hist_kept
typedef struct { char kind; const char *ref; bool found; } kept_u;
static bool kept_keep(hist_t *h, int i, void *u)
{
    (void)i;
    kept_u *x = u;
    if (same(h, x->kind, x->ref)) { h->kept = true; x->found = true; }
    return true;
}

bool hist_has(char kind, const char *ref)
{
    rd_t r;
    if (!r_open(&r)) return false;
    char l[300];
    hist_t h;
    bool got = false;
    while (!got && r_line(&r, l, sizeof l)) if (parse(l, &h) && same(&h, kind, ref)) got = true;
    f_close(&r.f);
    return got;
}

bool hist_kept(char kind, const char *ref)
{
    kept_u u = { kind, ref, false };
    return rewrite(NULL, kept_keep, &u) && u.found;
}

// ---- hist_remove, hist_clear
static bool rm_keep(hist_t *h, int i, void *u) { (void)i; kept_u *x = u; if (same(h, x->kind, x->ref)) { x->found = true; return false; } return true; }

bool hist_remove(char kind, const char *ref)
{
    kept_u u = { kind, ref, false };
    return rewrite(NULL, rm_keep, &u) && u.found;
}

bool hist_clear(void)
{
    f_unlink(H_NEW);
    FRESULT r = f_unlink(H_FILE);
    return r == FR_OK || r == FR_NO_FILE;
}

int hist_list(int from, int count, hist_fn fn, void *u)
{
    int n = 0;
    rd_t r;
    if (!r_open(&r)) return 0;
    char l[300];
    hist_t h;
    while (r_line(&r, l, sizeof l))
    {
        if (!parse(l, &h)) continue;
        if (n >= from && n < from + count && fn) fn(&h, n, u);
        n++;
    }
    f_close(&r.f);
    return n;
}
