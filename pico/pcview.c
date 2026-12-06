// PicoTube - pcview.c - the PC's screen on the MSX (SCREEN 5 or 8), see pcview.h
//
//   y   4  IN (pictures from the PC a second), OUT (taken by the MSX), LOST
//          (replaced before the MSX took them), MSX (its time a copy), PC
//   y  20  the picture, in a box in the middle (128 x 106 or 192 x 144,
//          centred in rows 20-163, black around it)
//   y 170  the first info line (what plays)
//   y 180  the second (play/pause, time, volume) or a message
//   y 194  the keys
//   y 204  the picture's settings, the bytes copied
//
// Only what changed goes to the MSX. The MSX writes each frame to one of its
// VRAM pages; what each page shows (the picture and the text lines) is kept
// here, from the takes. Each frame has a list for each page: the runs of the
// picture's bytes that differ from that page (or the whole picture, when that
// is less work), and the character cells of the text that differ.
#include <string.h>
#include <stdio.h>
#include "pcview.h"
#include "render.h"
#include "proto.h"
#include "digits.h"
#include "font3x6.h"
extern char font8x8_basic[128][8];     // (render.c)

#define AREA_Y      20
#define AREA_H      144
#define LINES       5
#define LINE_ROWS   8
#define LINE_CHARS  32
#define LINE_DATA   0x4000u         // line i's pixels at 4000h + i * 800h in the slot (bank 1; after a big picture: further on)
#define PV_BOX_H    106             // the player's picture box (SCREEN 8): its rows at most
#define PV_FREE_Y0  46              // the free rows between the progress bar and the spectrum: 46-153
#define PV_FREE_Y1  154
#define TAKES       5u
#define PAGES       3
#define RUNS_AT     0x6800u         // the runs for the pages: from here (bank 1) ...
#define RUNS_END    PT_TAB_OFFSET   // ... to the lists
#define RUN_COST    11              // a run costs the MSX about as much as this many bytes
#define OUTI_END    0xC400u         // the end of the MSX's 128 OUTIs (msx/picotube.asm)

static const int line_y[LINES] = { 4, 170, 180, 194, 204 };

typedef struct
{
    bool valid;
    int x, y, wb, h, screen;        // place (x in bytes), bytes a row, rows
    uint8_t data[VS_MAX_BYTES];
} snap_t;

// the player screen on a page: its state, and the widgets that are still blank there
typedef struct { ui_state u; uint8_t blank; bool ok; uint8_t rep; } page_ui_t;

typedef struct
{
    bool pic, fill;
    int x, y, wb, h, screen;
    unsigned bytes[PAGES];          // the picture bytes in each page's list
    char text[LINES][LINE_CHARS + 1];
    bool player;                    // a player frame: after the take, the page shows ui[page]
    unsigned line_at;               // (the text lines' pixels in the slot: 4000h, after a big picture further on)
    page_ui_t ui[2];                // (SCREEN 8: two pages)
} meta_t;

static struct
{
    int vw, vh, bw, bh;
    uint8_t bg;
    uint32_t box_from;
    bool box_on;
} V;

static snap_t snap[PAGES];
static page_ui_t page_ui[PAGES];
// the browser on a page: its rows' hashes (pcview_browser)
typedef struct { uint32_t h[BR_ROWS]; bool ok; uint8_t next; } page_br_t;
static page_br_t page_br[2];
static struct { bool browser; page_br_t br[2]; } bmeta[PT_SLOTS];
#if !defined(__arm__)              // (the host: the simulator)
#define BR_SHADOW                   // (the simulator: what each page's rows show, to check them)
static br_row br_written[PT_SLOTS][2][BR_ROWS], br_page[2][BR_ROWS];
#endif

static char page_text[PAGES][LINES][LINE_CHARS + 1];
static bool page_text_ok[PAGES];
static meta_t meta[PT_SLOTS];
static pv_rows_t *rows_mem;             // pcview_rows8's (in the scratch), while it is on
static bool scratch_on;
static uint32_t claims_now;
static uint32_t copied_sum, full_sum;
static unsigned copied_pct = 100;
unsigned pcview_dbg_runs, pcview_dbg_sent, pcview_dbg_rows;     // (the simulator: page 0's last list)

void pcview_reset(void)
{
    memset(&V, 0, sizeof V);
    V.box_on = true;
    V.box_from = ~0u;
    V.vw = V.vh = -1;
    for (int p = 0; p < PAGES; p++) { snap[p].valid = false; page_text_ok[p] = false; page_ui[p].ok = false; }
    page_br[0].ok = page_br[1].ok = false;
    memset(bmeta, 0, sizeof bmeta);
    memset(meta, 0, sizeof meta);
}

static bool still(uint32_t from) { return from == ~0u || claims_now < from + TAKES; }
static void sent(uint32_t *from) { if (*from == ~0u) *from = claims_now; }

// ---- a picture in the slot: in pieces from the slot's start. Column strips of 128 bytes
// at most (the MSX copies a row with its 128 OUTIs), each in rows that fit in a bank (its
// copy goes on to the next bank only at a bank's end); a copy rectangle a piece. A
// picture of one piece (all but the big ones): as it always was, from 0
typedef struct { int op; uint8_t *slot; const uint8_t *pic; uint8_t *out; uint8_t *tab; int n; unsigned vaddr; int rb; } piece_u;

static void piece(piece_u *u, int wb, int x0, int sw, int y0, int rows, unsigned at)
{
    for (int y = 0; y < rows && u->op != 2; y++)
    {
        size_t from = (size_t)(y0 + y) * wb + x0;
        if (u->op == 0) memcpy(u->slot + at + (unsigned)(y * sw), u->pic + from, (size_t)sw);
        else memcpy(u->out + from, u->pic + at + (unsigned)(y * sw), (size_t)sw);
    }
    if (u->op == 2) render_copy(u->tab, u->n++, at, u->vaddr + (unsigned)(y0 * u->rb + x0), sw, rows, u->rb);
}

static unsigned pic_pieces(int wb, int h, piece_u *u)
{
    int strip = wb > 128 ? 128 : wb;
    unsigned at = 0, end = 0;
    for (int x0 = 0; x0 < wb; x0 += strip)
    {
        int sw = wb - x0 < strip ? wb - x0 : strip;
        for (int y = 0; y < h; )
        {
            unsigned room = (((at | 0x3FFFu) + 1u) - at) / (unsigned)sw;
            if (!room) { at = (at | 0x3FFFu) + 1u; continue; }
            int n = (unsigned)(h - y) < room ? h - y : (int)room;
            piece(u, wb, x0, sw, y, n, at);
            at += (unsigned)(n * sw);
            end = at;
            at = (at + 3u) & ~3u;
            y += n;
        }
    }
    return end;
}

static unsigned pic_place(uint8_t *slot, const uint8_t *pic, int wb, int h)
{
    piece_u u = { 0, slot, pic, NULL, NULL, 0, 0, 0 };
    return pic_pieces(wb, h, &u);
}

static void pic_get(uint8_t *o, const uint8_t *slot, int wb, int h)
{
    piece_u u = { 1, NULL, slot, o, NULL, 0, 0, 0 };
    pic_pieces(wb, h, &u);
}

static int pic_copies(uint8_t *tab, int n, unsigned vaddr, int wb, int h, int rb)
{
    piece_u u = { 2, NULL, NULL, NULL, tab, n, vaddr, rb };
    pic_pieces(wb, h, &u);
    return u.n;
}

static unsigned up_to(unsigned a, unsigned b, unsigned step) { a = (a + step - 1u) / step * step; return a > b ? a : b; }

void pcview_take(const uint8_t *slot_data, int slot, int page)
{
    if (slot < 0 || slot >= (int)PT_SLOTS || page < 0 || page >= PAGES) return;
    meta_t *m = &meta[slot];
    snap_t *s = &snap[page];
    if (rows_mem && rows_mem->slot_on[slot])
    {
        if (page < 2) { memcpy(rows_mem->page_h[page], rows_mem->slot_h[slot][page], sizeof rows_mem->page_h[page]); rows_mem->page_ok[page] = true; }
        page_br[0].ok = page_br[1].ok = false;
        page_ui[page].ok = false;
        page_text_ok[page] = false;
        return;
    }
    if (rows_mem && page < 2) rows_mem->page_ok[page] = false;      // (it shows something else now)
    if (scratch_on)
    {
        // (the scratch is the pictures' memory: nothing of them is kept meanwhile)
        page_br[0].ok = page_br[1].ok = false;
        page_ui[page].ok = false;
        page_text_ok[page] = false;
        snap[page].valid = false;
        return;
    }
    if (bmeta[slot].browser)
    {
        if (page < 2)
        {
            page_br[page] = bmeta[slot].br[page];
#ifdef BR_SHADOW
            memcpy(br_page[page], br_written[slot][page], sizeof br_page[page]);
#endif
        }
        page_ui[page].ok = false;
        page_text_ok[page] = false;
        snap[page].valid = false;
        return;
    }
    for (int p = 0; p < 2; p++) page_br[p].ok = false;
    if (m->player) page_ui[page] = m->ui[page];
    else
    {
        // the text: every frame has all the lines (whole or the changed cells)
        memcpy(page_text[page], m->text, sizeof page_text[page]);
        page_text_ok[page] = true;
        page_ui[page].ok = false;
    }
    if (m->pic)
    {
        s->valid = true;
        s->x = m->x; s->y = m->y; s->wb = m->wb; s->h = m->h; s->screen = m->screen;
        pic_get(s->data, slot_data, m->wb, m->h);
        full_sum += (unsigned)(m->wb * m->h);
        copied_sum += m->bytes[page];
        if (full_sum >= 50000u)
        {
            copied_pct = copied_sum * 100u / full_sum;
            copied_sum = full_sum = 0;
        }
    }
    else if (m->fill) s->valid = false;
}

unsigned pcview_copied_pct(void) { return copied_pct; }

static void text8(uint8_t *d, const char *s)
{
    // SCREEN 8: through the SCREEN 5 text, white 15 -> FFh, black 0
    static uint8_t t5[128 * LINE_ROWS];
    memset(t5, 0, sizeof t5);
    render_text5(t5, 128, 0, 0, s, 15, 0);
    for (int i = 0; i < 128 * LINE_ROWS; i++)
    {
        d[i * 2] = (t5[i] >> 4) ? 0xFF : 0x00;
        d[i * 2 + 1] = (t5[i] & 15) ? 0xFF : 0x00;
    }
}

// ---------------------------------------------------------------- runs
// written from w->at in the slot (up to RUNS_END), never across a bank (FFh:
// on in the next one): [R#14] [8Eh] [A7-A0] [A13-A8 + 40h] [the MSX's entry
// into its OUTIs: lo, hi] [the bytes]
typedef struct { uint8_t *slot; unsigned at; unsigned count; } runs_t;

static bool run_put(runs_t *w, uint32_t vaddr, const uint8_t *data, int len)
{
    while (len > 0)
    {
        int n = len > 128 ? 128 : len;
        unsigned need = 6u + (unsigned)n, bank_end = (w->at | 0x3FFFu) + 1u;
        if (w->at + need + 1u > bank_end)           // (room for FFh / FEh after it)
        {
            if (bank_end + need + 1u > RUNS_END) return false;
            w->slot[w->at] = 0xFF;
            w->at = bank_end;
        }
        if (w->at + need + 1u > RUNS_END) return false;
        uint8_t *o = w->slot + w->at;
        unsigned entry = OUTI_END - 2u * (unsigned)n;
        o[0] = (uint8_t)((vaddr >> 14) & 7);
        o[1] = 0x8E;
        o[2] = (uint8_t)vaddr;
        o[3] = (uint8_t)(((vaddr >> 8) & 0x3F) | 0x40);
        o[4] = (uint8_t)entry;
        o[5] = (uint8_t)(entry >> 8);
        memcpy(o + 6, data, (size_t)n);
        w->at += need;
        w->count++;
        vaddr += (uint32_t)n;
        data += n;
        len -= n;
    }
    return true;
}

// the runs of pic (h rows of wb bytes) that differ from the page's copy;
// vrow0: the VRAM address of its first row on the page, rb: bytes a VRAM
// line. Returns the bytes sent (the runs' data), or -1: not worth it / no room
static int pic_runs(runs_t *w, const uint8_t *pic, const snap_t *s, int wb, int h, uint32_t vrow0, int rb)
{
    int sent = 0, cost = 0;
    for (int y = 0; y < h; y++)
    {
        const uint8_t *a = pic + y * wb, *b = s->data + y * wb;
        int x = 0;
        while (x < wb)
        {
            if (a[x] == b[x]) { x++; continue; }
            int st = x, en = x + 1, gap = 0;           // [st, en): the run
            for (int k = x + 1; k < wb; k++)
            {
                if (a[k] != b[k]) { en = k + 1; gap = 0; }
                else if (++gap > RUN_COST) break;
            }
            if (!run_put(w, vrow0 + (uint32_t)(y * rb + st), a + st, en - st)) return -1;
            sent += en - st;
            cost += en - st + RUN_COST;
            if (cost > wb * h) return -1;               // the whole picture is less work
            x = en;
        }
    }
    return sent;
}

// the character cells of line i that differ from old: 8 rows each
static bool line_runs(runs_t *w, const uint8_t *pix, const char *now, const char *old, int i, uint32_t base, int rb, bool s8)
{
    int cell = s8 ? 8 : 4;                              // bytes a character, a row
    int ln = (int)strnlen(now, LINE_CHARS), lo = (int)strnlen(old, LINE_CHARS);
    int end = ln > lo ? ln : lo;                        // (beyond both: blank on both)
    int c = 0;
    while (c < end)
    {
        char a = c < ln ? now[c] : ' ', b = c < lo ? old[c] : ' ';
        if (a == b) { c++; continue; }
        int st = c;
        while (c < end)
        {
            char x = c < ln ? now[c] : ' ', y = c < lo ? old[c] : ' ';
            if (x == y) break;
            c++;
        }
        for (int r = 0; r < LINE_ROWS; r++)
            if (!run_put(w, base + (uint32_t)((line_y[i] + r) * rb + st * cell), pix + r * rb + st * cell, (c - st) * cell))
                return false;
    }
    return true;
}

// ---------------------------------------------------------------- a frame
int pcview_frame(uint8_t *slot, int slot_no, const vs_dec *d, bool picture, const char *lines[LINES],
                 uint32_t claims, int screen, int bw, int bh, int mode)
{
    if (rows_mem) rows_mem->slot_on[slot_no] = false;
    claims_now = claims;
    bool s8 = screen == 8;
    int rb = s8 ? 256 : 128;            // bytes a VRAM line

    // the box, and the picture in it
    int w = picture ? d->w : 0, h = picture ? d->h : 0;
    if (w != V.vw || h != V.vh || bw != V.bw || bh != V.bh)
    {
        V.vw = w; V.vh = h; V.bw = bw; V.bh = bh;
        V.box_on = true;
        V.box_from = ~0u;
    }
    // (a box taller than the area: the big pictures, on the whole screen's
    // middle; the text lines in its way are not drawn)
    bool big = bh > AREA_H;
    int bx = (256 - bw) / 2, by = big ? (212 - bh) / 2 : AREA_Y + (AREA_H - bh) / 2;
    int px = bx + ((bw - w) / 2 & ~1), py = by + (bh - h) / 2;
    int wb = s8 ? w : w / 2, xb = s8 ? px : px / 2;
    static bool was_big;
    bool fill = V.box_on, fill_all = fill && (big || was_big);
    if (fill)
    {
        sent(&V.box_from);
        if (!still(V.box_from)) { V.box_on = false; was_big = big; }
    }
    unsigned pic_end = picture ? pic_place(slot, d->fb, wb, h) : 0;
    unsigned line_at = up_to(pic_end, LINE_DATA, 0x800u), runs_at = line_at + LINES * 0x800u;
    bool hide[LINES];
    for (int i = 0; i < LINES; i++) hide[i] = big && line_y[i] + LINE_ROWS > by && line_y[i] < by + bh;

    // the text lines: all of them, rendered (the pages need different parts)
    meta_t *m = &meta[slot_no];
    bmeta[slot_no].browser = false;
    m->player = false;
    for (int i = 0; i < LINES; i++)
    {
        snprintf(m->text[i], sizeof m->text[i], "%s", lines[i] ? lines[i] : "");
        uint8_t *p = slot + line_at + (unsigned)i * 0x800u;
        if (s8) text8(p, m->text[i]);
        else
        {
            memset(p, 0, 128 * LINE_ROWS);
            render_text5(p, 128, 0, 0, m->text[i], 15, 0);
        }
        if (hide[i]) { memset(m->text[i], 1, LINE_CHARS); m->text[i][LINE_CHARS] = 0; }    // (not drawn: whole when it shows again)
    }

    // a list for each page
    m->pic = picture;
    m->fill = fill;
    m->x = xb; m->y = py; m->wb = wb; m->h = h; m->screen = screen;
    m->line_at = line_at;
    int most = 0;
    runs_t rw = { slot, runs_at, 0 };
    for (int pg = 0; pg < PAGES; pg++)
    {
        uint8_t *tab = render_tab(slot, pg);
        int n = 0;
        m->bytes[pg] = 0;
        uint32_t base = (uint32_t)pg * (s8 ? 65536u : 32768u);
        if (fill_all) { render_fill(tab, n++, 0x00, 0, 0, 256, 212); page_text_ok[pg] = false; }
        else if (fill) render_fill(tab, n++, 0x00, 0, AREA_Y, 256, AREA_H);

        // this page's runs: the picture's and the text's
        unsigned start = (rw.at + 3u) & ~3u, keep_at = rw.at, keep_count = rw.count;
        rw.at = start;
        bool pic_whole = false;
        if (picture)
        {
            const snap_t *s = &snap[pg];
            pic_whole = fill || !s->valid || s->x != xb || s->y != py || s->wb != wb || s->h != h || s->screen != screen;
            if (!pic_whole)
            {
                unsigned r0 = rw.count, a0 = rw.at;
                int sentb = pic_runs(&rw, d->fb, s, wb, h, base + (uint32_t)(py * rb + xb), rb);
                if (sentb < 0) { rw.at = a0; rw.count = r0; pic_whole = true; }
                else m->bytes[pg] = (unsigned)sentb;
                if (pg == 0) { pcview_dbg_runs = rw.count - r0; pcview_dbg_sent = (unsigned)(sentb < 0 ? 0 : sentb); pcview_dbg_rows = (unsigned)h; }
            }
        }
        bool lines_whole = !page_text_ok[pg];
        if (!lines_whole)
        {
            unsigned r0 = rw.count, a0 = rw.at;
            for (int i = 0; i < LINES && !lines_whole; i++)
                if (!hide[i] && !line_runs(&rw, slot + line_at + (unsigned)i * 0x800u, m->text[i], page_text[pg][i], i, base, rb, s8))
                    lines_whole = true;
            if (lines_whole) { rw.at = a0; rw.count = r0; }
        }
        if (rw.at > start)
        {
            rw.slot[rw.at++] = 0xFE;
            uint8_t *rr = tab + 2 + n * 8;
            rr[0] = (uint8_t)(R_RUNS | (start & 0xFCu));
            rr[1] = (uint8_t)(start >> 8);
            rr[2] = rr[3] = rr[4] = rr[5] = rr[6] = rr[7] = 0;
            n++;
        }
        else { rw.at = keep_at; rw.count = keep_count; }

        if (pic_whole)
        {
            n = pic_copies(tab, n, (unsigned)(py * rb + xb), wb, h, rb);
            m->bytes[pg] = (unsigned)(wb * h);
        }
        if (lines_whole)
            for (int i = 0; i < LINES; i++)
            {
                if (hide[i]) continue;
                unsigned off = line_at + (unsigned)i * 0x800u;
                render_copy(tab, n++, off, (unsigned)line_y[i] * (unsigned)rb, s8 ? 256 : 128, LINE_ROWS, rb);
            }
        render_table(tab, n, !s8, mode);
        if (n > most) most = n;
    }

    // SCREEN 5's palette: the picture's, with 0 black and 15 white for the text
    if (!s8)
    {
        uint8_t *pal = slot + PT_PAL_OFFSET;
        if (picture) memcpy(pal, d->pal, 32);
        else
        {
            static const uint8_t grey[32] = { 0x00, 0, 0x11, 1, 0x22, 2, 0x33, 3, 0x44, 4, 0x55, 5, 0x66, 6, 0x07, 0,
                                              0x70, 0, 0x00, 7, 0x77, 0, 0x70, 7, 0x07, 7, 0x40, 2, 0x55, 5, 0x77, 7 };
            memcpy(pal, grey, 32);
        }
        pal[0] = 0x00; pal[1] = 0x00;
        pal[30] = 0x77; pal[31] = 0x07;
    }
    return most;
}

// ================================================================ the player screen
#define C_NAVY    0x01
#define C_BLUE    0x4B
#define C_CYAN    0xCF
#define C_WHITE   0xFF
#define C_GREY    0x92
#define C_GREEN   0xE9
#define C_YELLOW  0xFC
#define C_RED     0x3C
#define C_GREY_D  0x49
#define C_GREY_L  0xB7
#define C_TRACK   0x6D

enum { W_TOP, W_HEAD, W_SEEK, W_VIZ, W_BOT, W_N };
static const int w_y0[W_N] = { 0, 12, 37, 155, 202 }, w_y1[W_N] = { 10, 36, 45, 200, 212 };   // [y0, y1)
#define VIZ_BOT   199               // the lowest row of the bars
#define BLOCKS    11                // 11 blocks of 3 rows and a gap
#define SCOPE_MID 177

static bool w_same(int w, const ui_state *a, const ui_state *b)
{
    switch (w)
    {
    case W_TOP: return !strcmp(a->top, b->top);
    case W_HEAD: return !strcmp(a->time, b->time) && !strcmp(a->title, b->title) && !strcmp(a->info, b->info);
    case W_SEEK: return a->knob == b->knob;
    case W_VIZ:
        if (a->viz != b->viz) return false;
        if (a->viz == UI_SPECTRUM) return !memcmp(a->lv, b->lv, sizeof a->lv) && !memcmp(a->peak, b->peak, sizeof a->peak) && !memcmp(a->vu, b->vu, 2);
        if (a->viz == UI_SCOPE) return !memcmp(a->scope, b->scope, sizeof a->scope) && !memcmp(a->vu, b->vu, 2);
        return true;
    default: return a->state == b->state && a->shf == b->shf && a->rep == b->rep && a->mute == b->mute && a->vol == b->vol && !strcmp(a->eq, b->eq);
    }
}

static void w_copy(int w, ui_state *d, const ui_state *s)
{
    switch (w)
    {
    case W_TOP: memcpy(d->top, s->top, sizeof d->top); break;
    case W_HEAD: memcpy(d->time, s->time, sizeof d->time); memcpy(d->title, s->title, sizeof d->title); memcpy(d->info, s->info, sizeof d->info); break;
    case W_SEEK: d->knob = s->knob; break;
    case W_VIZ: d->viz = s->viz; memcpy(d->lv, s->lv, sizeof d->lv); memcpy(d->peak, s->peak, sizeof d->peak); memcpy(d->vu, s->vu, 2); memcpy(d->scope, s->scope, sizeof d->scope); break;
    default: d->state = s->state; d->shf = s->shf; d->rep = s->rep; d->mute = s->mute; d->vol = s->vol; memcpy(d->eq, s->eq, sizeof d->eq); break;
    }
}

// row r of character ch: the MSX's own font (it sends it at the start, W_FONT;
// bit 7 at the left, the letters in bits 7-2), else a stand-in
static uint8_t glyph(unsigned char ch, int r)
{
    if (pt_font_n >= 2048u) return pt_font[ch * 8u + (unsigned)r];
    uint8_t b = (uint8_t)font8x8_basic[ch < 128 ? ch : '?'][r], o = 0;
    for (int i = 0; i < 8; i++) if ((b >> i) & 1) o |= (uint8_t)(0x80 >> i);
    return o;
}

// row r (0-7) of a text at x: 6-pixel characters (as PicoAmp's titles), or
// 8-pixel ones (its title bar, its bottom row: the letter one pixel in)
static void text_row(uint8_t *o, int x, int r, const char *s, uint8_t fg, int cell)
{
    for (; *s && x < 256; s++, x += cell)
    {
        uint8_t bits = glyph((unsigned char)*s, r);
        if (cell == 8) bits >>= 1;
        if (cell == 4)
        {
            // narrow: PicoTube's own 3 x 6 letters (font3x6.h), in rows 1-6
            unsigned char ch = (unsigned char)*s;
            if (ch < 32 || ch > 126) ch = '?';
            bits = r >= 1 && r <= 6 ? font3x6[ch - 32][r - 1] : 0;
        }
        for (int c = 0; c < cell && x + c < 256; c++)
            if (bits & (0x80 >> c)) o[x + c] = fg;
    }
}

// PicoAmp's big time: 7-segment digits 16 x 24, the colon 8 x 24; row r (0-23)
static void big_row(uint8_t *o, int x, int r, const char *s, uint8_t fg)
{
    for (; *s && x < 256; s++)
    {
        uint16_t bits;
        int w = 16;
        if (*s >= '0' && *s <= '9') bits = big_digit[*s - '0'][r];
        else if (*s == '-') bits = big_minus[r];
        else if (*s == ':') { bits = (uint16_t)(big_colon[r] << 8); w = 8; }
        else { x += 16; continue; }
        for (int c = 0; c < w && x + c < 256; c++)
            if (bits & (0x8000 >> c)) o[x + c] = fg;
        x += w;
    }
}

// a column of blocks: block k (0 at the bottom) lit when k < lit, the peak block white
static void blocks_row(uint8_t *o, int x, int w, int y, int lit, int peak)
{
    int from_bot = VIZ_BOT - y, k = from_bot / 4, in = from_bot % 4;
    if (k >= BLOCKS || in == 3) return;                         // (the gap)
    uint8_t c = 0;
    if (k < lit) c = k < 7 ? C_GREEN : k < 9 ? C_YELLOW : C_RED;
    else if (peak > 0 && k == peak - 1) c = C_WHITE;
    if (!c) return;
    for (int i = 0; i < w; i++) o[x + i] = c;
}

static int lv_blocks(int lv) { return (lv * BLOCKS + 15) / 31; }

static int scope_y(int8_t v) { int y = SCOPE_MID - v * 21 / 128; return y < 156 ? 156 : y > VIZ_BOT ? VIZ_BOT : y; }

// row y of the player screen as u shows it (blank: the widget w is not drawn yet: background)
static void ui_row(const ui_state *u, int w, bool blank, int y, uint8_t *o)
{
    uint8_t bg = u->dark ? 0x00 : u->bg;
    memset(o, bg, 256);
    if (blank) return;
    if (u->dark && w != W_VIZ) return;
    switch (w)
    {
    case W_TOP:
        memset(o, C_BLUE, 256);
        if (y >= 1 && y <= 8)
        {
            text_row(o, 0, y - 1, "PICOTUBE", C_WHITE, 8);
            text_row(o, 88, y - 1, u->top, C_WHITE, 8);
        }
        // PicoAmp's boxes at the right: ? the help, X close (the menu)
        memset(o + 232, C_CYAN, 12);
        memset(o + 244, C_RED, 12);
        if (y >= 1 && y <= 8)
        {
            text_row(o, 234, y - 1, "?", C_NAVY, 8);
            text_row(o, 246, y - 1, "X", C_WHITE, 8);
        }
        break;
    case W_HEAD:
        if (y >= 12 && y < 36) big_row(o, 2, y - 12, u->time, C_RED);
        if (y >= 13 && y < 21) text_row(o, 106, y - 13, u->title, C_YELLOW, 6);
        if (y >= 24 && y < 32) text_row(o, 106, y - 24, u->info, C_GREEN, 6);
        break;
    case W_SEEK:
    {
        // PicoAmp's: a track of two rows and its round knob
        if (y == 40 || y == 41) for (int x = 8; x < 248; x++) o[x] = C_TRACK;
        if (u->knob != 255)
        {
            uint8_t bits = pa_icons[7][y - 37];
            int kx = 4 + u->knob;
            for (int c = 0; c < 8; c++) if (bits & (0x80 >> c)) o[kx + c] = C_WHITE;
        }
        break;
    }
    case W_VIZ:
        if (u->viz == UI_VIZ_OFF) break;
        // the VU meters at the right, L and R
        blocks_row(o, 226, 12, y, lv_blocks(u->vu[0]), 0);
        blocks_row(o, 242, 12, y, lv_blocks(u->vu[1]), 0);
        if (u->viz == UI_SPECTRUM)
            for (int b = 0; b < UI_BANDS; b++) blocks_row(o, 4 + b * 9, 8, y, lv_blocks(u->lv[b]), lv_blocks(u->peak[b]));
        else
        {
            if (y == SCOPE_MID) for (int x = 4; x < 220; x++) o[x] = C_GREY_D;
            int prev = scope_y(u->scope[0]);
            for (int x = 4; x < 220; x++)
            {
                int i = (x - 4) * (UI_WAVE - 1) / 215;
                int sy = scope_y(u->scope[i]);
                int lo = sy < prev ? sy : prev, hi = sy < prev ? prev : sy;
                if (y >= lo && y <= hi) o[x] = C_GREEN;
                prev = sy;
            }
        }
        break;
    default:
        if (y < 203 || y > 210) break;
        // PicoAmp's bottom row: the controls, SHF, REP (green when on), EQ, VOL and its blocks
        for (int i = 0; i < 7; i++)
        {
            bool on = (i == 2 && u->state == UI_PLAY) || (i == 3 && u->state == UI_PAUSE) || (i == 4 && u->state == UI_STOP);
            uint8_t bits = pa_icons[i][y - 203];
            for (int c = 0; c < 8; c++) if (bits & (0x80 >> c)) o[i * 8 + c] = on ? C_WHITE : C_GREY_L;
        }
        text_row(o, 64, y - 203, "SHF", u->shf ? C_GREEN : C_GREY_D, 8);
        text_row(o, 96, y - 203, "REP", u->rep ? C_GREEN : C_GREY_D, 8);
        text_row(o, 128, y - 203, "EQ", C_GREY_L, 8);
        text_row(o, 146, y - 203, u->eq, C_WHITE, 6);
        text_row(o, 176, y - 203, "VOL", C_GREY_L, 8);
        if (y >= 204 && y <= 209)
            for (int i = 0; i < 8; i++)
            {
                uint8_t c = i < u->vol ? (u->mute ? C_RED : C_GREEN) : C_GREY_D;
                for (int x = 0; x < 5; x++) o[204 + i * 6 + x] = c;      // (to x 250)
            }
        break;
    }
}

// the runs of row a that differ from b (VRAM address of the row: v)
static bool row_runs(runs_t *w, const uint8_t *a, const uint8_t *b, uint32_t v)
{
    int x = 0;
    while (x < 256)
    {
        if (a[x] == b[x]) { x++; continue; }
        int st = x, en = x + 1, gap = 0;
        for (int k = x + 1; k < 256; k++)
        {
            if (a[k] != b[k]) { en = k + 1; gap = 0; }
            else if (++gap > RUN_COST) break;
        }
        if (!run_put(w, v + (uint32_t)st, a + st, en - st)) return false;
        x = en;
    }
    return true;
}

int pcview_player(uint8_t *slot, int slot_no, const vs_dec *d, bool picture, const ui_state *u,
                  uint32_t claims, int bw, int bh, int mode)
{
    claims_now = claims;
    if (rows_mem) rows_mem->slot_on[slot_no] = false;
    const int rb = 256;
    int w = picture ? d->w : 0, h = picture ? d->h : 0;
    uint8_t bgc = u->dark ? 0x00 : u->bg;
    // (a box taller than the player's: the big pictures; the widgets in its
    // way are not drawn. To or from such a box: the whole screen again)
    // the picture's place: the player's box (128 x 106) as always; a bigger one (the BIG
    // test's) in the free rows between the progress bar and the spectrum, centred, when
    // its picture fits there (a 16:9 one up to 192 x 108); a taller picture over the
    // spectrum, the widgets in its way not drawn. To or from a bigger box: the whole
    // screen again
    bool norm = bw <= 128 && bh <= PV_BOX_H, was_norm = V.bw <= 128 && V.bh <= PV_BOX_H;
    bool fits = !norm && h <= PV_FREE_Y1 - PV_FREE_Y0, big = !norm && !fits;
    if (w != V.vw || h != V.vh || bw != V.bw || bh != V.bh || bgc != V.bg)
    {
        if (!norm || !was_norm) page_ui[0].ok = page_ui[1].ok = false;
        V.vw = w; V.vh = h; V.bw = bw; V.bh = bh; V.bg = bgc;
        V.box_on = true;
        V.box_from = ~0u;
    }
    int eh = fits ? PV_FREE_Y1 - PV_FREE_Y0 : bh;       // (the box's rows on the screen)
    int bx = (256 - bw) / 2, by = fits ? PV_FREE_Y0 : big && UI_BOX_Y + bh > 212 ? 212 - bh : UI_BOX_Y;
    int px = bx + ((bw - w) / 2 & ~1), py = by + (eh - h) / 2;
    bool fill = V.box_on;
    if (fill)
    {
        sent(&V.box_from);
        if (!still(V.box_from)) V.box_on = false;
    }
    unsigned pic_end = picture ? pic_place(slot, d->fb, w, h) : 0;
#define W_HID(wi) (big && w_y1[wi] > by && w_y0[wi] < by + eh)

    meta_t *m = &meta[slot_no];
    bmeta[slot_no].browser = false;
    m->player = true;
    m->pic = picture;
    m->fill = fill;
    m->x = px; m->y = py; m->wb = w; m->h = h; m->screen = 8;
    int most = 0;
    runs_t rw = { slot, up_to(pic_end, RUNS_AT, 4u), 0 };
    static uint8_t ra[256], rb_[256];
    for (int pg = 0; pg < 2; pg++)
    {
        uint8_t *tab = render_tab(slot, pg);
        int n = 0;
        m->bytes[pg] = 0;
        uint32_t base = (uint32_t)pg * 65536u;
        page_ui_t *old = &page_ui[pg], *aft = &m->ui[pg];
        // the whole screen again: the page unknown, or another background
        bool full = !old->ok || (old->u.dark ? 0x00 : old->u.bg) != bgc;
        if (full)
        {
            render_fill(tab, n++, bgc, 0, 0, 256, 212);
            aft->u = *u;
            aft->blank = (1u << W_N) - 1u;
        }
        else
        {
            *aft = *old;
            if (fill) render_fill(tab, n++, bgc, bx, by, bw, eh);
        }
        aft->ok = true;
        aft->u.bg = u->bg;
        aft->u.dark = u->dark;

        unsigned start = (rw.at + 3u) & ~3u, keep_at = rw.at, keep_count = rw.count;
        rw.at = start;
        bool pic_whole = false;
        if (picture)
        {
            const snap_t *s = &snap[pg];
            pic_whole = full || fill || !s->valid || s->x != px || s->y != py || s->wb != w || s->h != h || s->screen != 8;
            if (!pic_whole)
            {
                unsigned r0 = rw.count, a0 = rw.at;
                int sentb = pic_runs(&rw, d->fb, s, w, h, base + (uint32_t)(py * rb + px), rb);
                if (sentb < 0) { rw.at = a0; rw.count = r0; pic_whole = true; }
                else m->bytes[pg] = (unsigned)sentb;
            }
        }
        // the widgets: the rows of those that changed, against what the page has
        for (int wi = 0; wi < W_N; wi++)
        {
            bool was_blank = (aft->blank >> wi) & 1;
            if (W_HID(wi)) { aft->blank |= (uint8_t)(1u << wi); continue; }      // (under the picture)
            if (!was_blank && w_same(wi, u, &aft->u)) continue;
            unsigned r0 = rw.count, a0 = rw.at;
            bool ok = true;
            for (int y = w_y0[wi]; y < w_y1[wi] && ok; y++)
            {
                ui_row(u, wi, false, y, ra);
                ui_row(&aft->u, wi, was_blank, y, rb_);
                ok = row_runs(&rw, ra, rb_, base + (uint32_t)(y * rb));
            }
            if (!ok) { rw.at = a0; rw.count = r0; continue; }      // (no room: the next frame)
            w_copy(wi, &aft->u, u);
            aft->blank &= (uint8_t)~(1u << wi);
        }
        // two rows of the widgets again, whole, round and round: a byte that
        // went wrong on the way to the VDP does not stay
        for (int k = 0; k < 2; k++)
        {
            int idx = aft->rep, wi = 0, y = 0;
            for (wi = 0; wi < W_N; wi++)
            {
                int n_rows = w_y1[wi] - w_y0[wi];
                if (idx < n_rows) { y = w_y0[wi] + idx; break; }
                idx -= n_rows;
            }
            if (wi == W_N) { aft->rep = 0; continue; }
            if (W_HID(wi)) { aft->rep++; continue; }
            ui_row(&aft->u, wi, (aft->blank >> wi) & 1, y, ra);
            unsigned r0 = rw.count, a0 = rw.at;
            if (!run_put(&rw, base + (uint32_t)(y * rb), ra, 256)) { rw.at = a0; rw.count = r0; break; }
            aft->rep++;
        }
        if (rw.at > start)
        {
            rw.slot[rw.at++] = 0xFE;
            uint8_t *rr = tab + 2 + n * 8;
            rr[0] = (uint8_t)(R_RUNS | (start & 0xFCu));
            rr[1] = (uint8_t)(start >> 8);
            rr[2] = rr[3] = rr[4] = rr[5] = rr[6] = rr[7] = 0;
            n++;
        }
        else { rw.at = keep_at; rw.count = keep_count; }
        if (pic_whole)
        {
            n = pic_copies(tab, n, (unsigned)(py * rb + px), w, h, rb);
            m->bytes[pg] = (unsigned)(w * h);
        }
        render_table(tab, n, false, mode);
        if (n > most) most = n;
    }
    return most;
}

// ================================================================ the browser (SCREEN 7)
// PicoAmp's palette (its picoamp.asm, the V9938's RB, G bytes)
static const uint8_t pa_palette[32] = { 0x00, 0x00, 0x00, 0x00, 0x13, 0x01, 0x26, 0x02, 0x37, 0x06, 0x77, 0x07, 0x45, 0x04, 0x01, 0x04,
                                        0x22, 0x07, 0x71, 0x07, 0x70, 0x04, 0x71, 0x01, 0x66, 0x02, 0x23, 0x02, 0x02, 0x00, 0x56, 0x05 };
#define BR_Y0 2                     // the first row's line (26 rows of 8: 208 of the 212)


static uint32_t row_hash(const br_row *r)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < BR_COLS; i++) { h = (h ^ (uint8_t)r->t[i]) * 16777619u; h = (h ^ r->fg[i]) * 16777619u; h = (h ^ r->bk[i]) * 16777619u; }
    return (h ^ r->bg) * 16777619u;
}

// pixel row r (0-7) of a text row: 256 bytes, two pixels a byte (the left one high)
static void br_pixels(const br_row *row, int r, uint8_t *o)
{
    uint8_t px[512];
    memset(px, row->bg, sizeof px);
    for (int c = 0; c < BR_COLS; c++)
        if (row->bk[c]) memset(px + c * 6, row->bk[c], 6);
    for (int c = 0; c < BR_COLS; c++)
    {
        char ch = row->t[c];
        if (!ch) break;
        if (ch == ' ') continue;
        uint8_t bits = glyph((unsigned char)ch, r);
        for (int i = 0; i < 6; i++) if (bits & (0x80 >> i)) px[c * 6 + i] = row->fg[c];
    }
    for (int x = 0; x < 256; x++) o[x] = (uint8_t)(px[2 * x] << 4 | px[2 * x + 1]);
}

static const br_row *blank_row(void)
{
    static br_row b;
    static bool made;
    if (!made) { memset(&b, 0, sizeof b); memset(b.t, ' ', BR_COLS); b.bg = P_NAVY; made = true; }
    return &b;
}

int pcview_browser(uint8_t *slot, int slot_no, br_row_fn row_of, uint32_t claims, int mode)
{
    claims_now = claims;
    if (rows_mem) rows_mem->slot_on[slot_no] = false;
    meta[slot_no].player = false;
    meta[slot_no].pic = false;
    meta[slot_no].fill = false;
    bmeta[slot_no].browser = true;
    memcpy(slot + PT_PAL_OFFSET, pa_palette, 32);
    uint32_t hv[BR_ROWS], h0 = row_hash(blank_row());
    br_row row;
    for (int r = 0; r < BR_ROWS; r++) { row_of(r, &row); hv[r] = row_hash(&row); }
    runs_t rw = { slot, RUNS_AT, 0 };
    int most = 0;
    for (int pg = 0; pg < 2; pg++)
    {
        uint8_t *tab = render_tab(slot, pg);
        int n = 0;
        page_br_t *aft = &bmeta[slot_no].br[pg];
        *aft = page_br[pg];
        uint32_t base = (uint32_t)pg * 65536u;
#ifdef BR_SHADOW
        memcpy(br_written[slot_no][pg], br_page[pg], sizeof br_page[pg]);
#endif
        if (!aft->ok)
        {
            // the page unknown: all navy (two fills: 256 pixels each), its rows blank
            render_fill(tab, n++, (uint8_t)(P_NAVY << 4 | P_NAVY), 0, 0, 256, 212);
            render_fill(tab, n++, (uint8_t)(P_NAVY << 4 | P_NAVY), 256, 0, 256, 212);
            for (int r = 0; r < BR_ROWS; r++)
            {
                aft->h[r] = h0;
#ifdef BR_SHADOW
                br_written[slot_no][pg][r] = *blank_row();
#endif
            }
            aft->ok = true;
            aft->next = 0;
        }
        unsigned start = (rw.at + 3u) & ~3u, keep_at = rw.at, keep_count = rw.count;
        rw.at = start;
        // the rows that changed, and one more again (round and round)
        int again = aft->next;
        for (int r = 0; r < BR_ROWS; r++)
        {
            if (hv[r] == aft->h[r] && r != again) continue;
            unsigned r0 = rw.count, a0 = rw.at;
            bool ok = true;
            uint8_t px[256];
            row_of(r, &row);
            for (int k = 0; k < 8 && ok; k++)
            {
                br_pixels(&row, k, px);
                ok = run_put(&rw, base + (uint32_t)((BR_Y0 + r * 8 + k) * 256), px, 256);
            }
            if (!ok) { rw.at = a0; rw.count = r0; break; }          // (no room: the rest the next frame)
            aft->h[r] = hv[r];
#ifdef BR_SHADOW
            br_written[slot_no][pg][r] = row;
#endif
            if (r == again) aft->next = (uint8_t)((again + 1) % BR_ROWS);
        }
        if (rw.at > start)
        {
            rw.slot[rw.at++] = 0xFE;
            uint8_t *rr = tab + 2 + n * 8;
            rr[0] = (uint8_t)(R_RUNS | (start & 0xFCu));
            rr[1] = (uint8_t)(start >> 8);
            rr[2] = rr[3] = rr[4] = rr[5] = rr[6] = rr[7] = 0;
            n++;
        }
        else { rw.at = keep_at; rw.count = keep_count; }
        render_table(tab, n, true, mode);
        if (n > most) most = n;
    }
    return most;
}

bool pcview_dbg_browser_row(int slot_no, int page, int y, uint8_t *row)
{
#ifdef BR_SHADOW
    if (!bmeta[slot_no].browser || page < 0 || page > 1) return false;
    int r = (y - BR_Y0) / 8;
    if (y < BR_Y0 || r >= BR_ROWS) { memset(row, P_NAVY << 4 | P_NAVY, 256); return true; }
    br_pixels(&br_written[slot_no][page][r], (y - BR_Y0) % 8, row);
    return true;
#else
    (void)slot_no; (void)page; (void)y; (void)row;
    return false;
#endif
}

// (the simulator) row y of the player screen as the page shows it after taking slot_no; false: not a player frame
bool pcview_dbg_player_row(int slot_no, int page, int y, uint8_t *row)
{
    const meta_t *m = &meta[slot_no];
    if (!m->player || page < 0 || page > 1) return false;
    const page_ui_t *pu = &m->ui[page];
    memset(row, pu->u.dark ? 0x00 : pu->u.bg, 256);
    for (int w = 0; w < W_N; w++)
        if (y >= w_y0[w] && y < w_y1[w]) ui_row(&pu->u, w, (pu->blank >> w) & 1, y, row);
    return true;
}

bool pcview_slot_pic(int slot_no, int *x, int *y, int *wb, int *h, int *screen)
{
    if (slot_no < 0 || slot_no >= (int)PT_SLOTS || !meta[slot_no].pic) return false;
    *x = meta[slot_no].x; *y = meta[slot_no].y; *wb = meta[slot_no].wb; *h = meta[slot_no].h; *screen = meta[slot_no].screen;
    return true;
}

const char *pcview_dbg_text(int slot_no, int line) { return meta[slot_no].text[line]; }     // (the simulator)
unsigned pcview_dbg_line_at(int slot_no) { return meta[slot_no].line_at; }
void pcview_dbg_pic(int slot_no, const uint8_t *slot, uint8_t *o) { pic_get(o, slot, meta[slot_no].wb, meta[slot_no].h); }

// ---------------------------------------------------------------- another screen's memory
uint8_t *pcview_scratch(size_t *n)
{
    for (int p = 0; p < PAGES; p++) { snap[p].valid = false; page_ui[p].ok = false; page_text_ok[p] = false; }
    scratch_on = true;
    if (n) *n = sizeof snap;
    return (uint8_t *)snap;
}

void pcview_scratch_end(void)
{
    scratch_on = false;
    rows_mem = NULL;
    for (int p = 0; p < PAGES; p++) { snap[p].valid = false; page_ui[p].ok = false; page_text_ok[p] = false; }
}

static uint32_t px_hash(const uint8_t *o)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 256; i++) h = (h ^ o[i]) * 16777619u;
    return h;
}

int pcview_rows8(uint8_t *slot, int slot_no, pv_row_fn row, uint8_t bg, pv_rows_t *rs, uint32_t claims, int mode)
{
    claims_now = claims;
    rows_mem = rs;
    meta[slot_no].player = false;
    meta[slot_no].pic = false;
    meta[slot_no].fill = false;
    bmeta[slot_no].browser = false;
    rs->slot_on[slot_no] = true;
    runs_t rw = { slot, RUNS_AT, 0 };
    int most = 0;
    uint8_t px[256];
    for (int pg = 0; pg < 2; pg++)
    {
        uint8_t *tab = render_tab(slot, pg);
        int n = 0;
        uint32_t *aft = rs->slot_h[slot_no][pg];
        uint32_t base = (uint32_t)pg * 65536u;
        if (!rs->page_ok[pg])
        {
            // unknown: all of it the background (one fill), then the rows that are more
            memset(px, bg, sizeof px);
            uint32_t hb = px_hash(px);
            render_fill(tab, n++, bg, 0, 0, 256, 212);
            for (int y = 0; y < PV_ROWS; y++) aft[y] = hb ? hb : 1;
        }
        else memcpy(aft, rs->page_h[pg], sizeof rs->page_h[pg]);
        unsigned start = (rw.at + 3u) & ~3u, keep_at = rw.at, keep_count = rw.count;
        rw.at = start;
        int again = rs->next[pg];
        for (int y = 0; y < PV_ROWS; y++)
        {
            row(y, px);
            uint32_t h = px_hash(px);
            if (!h) h = 1;
            if (h == aft[y] && y != again) continue;
            unsigned r0 = rw.count, a0 = rw.at;
            if (!run_put(&rw, base + (uint32_t)y * 256u, px, 256)) { rw.at = a0; rw.count = r0; break; }
            aft[y] = h;
            if (y == again) rs->next[pg] = (uint8_t)((again + 1) % PV_ROWS);
        }
        if (rw.at > start)
        {
            rw.slot[rw.at++] = 0xFE;
            uint8_t *rr = tab + 2 + n * 8;
            rr[0] = (uint8_t)(R_RUNS | (start & 0xFCu));
            rr[1] = (uint8_t)(start >> 8);
            rr[2] = rr[3] = rr[4] = rr[5] = rr[6] = rr[7] = 0;
            n++;
        }
        else { rw.at = keep_at; rw.count = keep_count; }
        render_table(tab, n, false, mode);
        if (n > most) most = n;
    }
    return most;
}

void pcview_text(uint8_t *o, int x, int r, const char *s, uint8_t fg, int cell) { text_row(o, x, r, s, fg, cell); }
