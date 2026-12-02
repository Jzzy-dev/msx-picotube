// PicoTube - video for the MSX2 with a PicoVerse 2350
// render.c - the moving test picture for the video modes
//
// A plasma (four sine waves), a white bar that sweeps across (shows tearing
// and stutter) and a text line with the mode and the frame rate the MSX
// really shows. SCREEN 5 also turns its palette, so palette changes on the
// frame flip are tested too.
#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include "render.h"
#include "proto.h"
#include "font8x8_basic.h"

static int8_t sin8[256];
static uint8_t hue_r[256], hue_g[256], hue_b[256];

static int isin(int a)                  // sine of a/256 turn, -127..127, no libm
{
    // parabola approximation of sine, good enough for a plasma
    a &= 255;
    int s = 1;
    if (a >= 128) { a -= 128; s = -1; }
    int x = a * 2 - 128;                // -128..126
    int v = 127 - (x * x) / 129;        // 0..127..0
    return s * v;
}

void render_init(void)
{
    for (int i = 0; i < 256; i++) sin8[i] = (int8_t)isin(i);
    for (int i = 0; i < 256; i++)
    {
        hue_r[i] = (uint8_t)(128 + isin(i));
        hue_g[i] = (uint8_t)(128 + isin(i + 85));
        hue_b[i] = (uint8_t)(128 + isin(i + 171));
    }
}

typedef struct
{
    int screen, w, h, x0, y0, rb;       // rb: bytes per VRAM line
} geom_t;

static geom_t geom(int mode)
{
    geom_t g;
    switch (mode)
    {
    case VM_S5_WIN:  g = (geom_t){5, 128, 106, 64, 53, 128}; break;
    case VM_S8_WIN:  g = (geom_t){8, 128, 106, 64, 53, 256}; break;
    case VM_S8_FULL: g = (geom_t){8, 256, 212, 0, 0, 256}; break;
    default:         g = (geom_t){5, 256, 212, 0, 0, 128}; break;
    }
    return g;
}

int render_frame_bytes(int mode)
{
    geom_t g = geom(mode);
    return g.screen == 5 ? g.w / 2 * g.h : g.w * g.h;
}

static inline int plasma(int x, int y, uint32_t t)
{
    int dx = x - 128, dy = y - 106;
    int r = (dx * dx + dy * dy) >> 7;
    return sin8[(x + (t >> 4)) & 255]
         + sin8[(y * 2 - (t >> 5)) & 255]
         + sin8[((x + y) + (t >> 3)) & 255]
         + sin8[(r + (t >> 2)) & 255];       // -508..508
}

static void put5(uint8_t *d, int wb, int x, int y, int c)
{
    uint8_t *p = d + y * wb + (x >> 1);
    if (x & 1) *p = (uint8_t)((*p & 0xF0) | c);
    else       *p = (uint8_t)((*p & 0x0F) | (c << 4));
}

static void text(uint8_t *d, const geom_t *g, int x, int y, const char *s, int fg, int bg)
{
    int wb = g->screen == 5 ? g->w / 2 : g->w;
    for (; *s; s++, x += 8)
    {
        if (x + 8 > g->w) break;
        const char *gl = font8x8_basic[(unsigned char)*s & 127];
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
            {
                int on = (gl[r] >> c) & 1;
                int col = on ? fg : bg;
                if (g->screen == 5) put5(d, wb, x + c, y + r, col);
                else d[(y + r) * wb + x + c] = (uint8_t)col;
            }
    }
}

int render_text5(uint8_t *d, int wb, int x, int y, const char *s, int fg, int bg)
{
    int w = wb * 2;
    for (; *s; s++, x += 8)
    {
        if (x + 8 > w) break;
        unsigned char ch = (unsigned char)*s;
        const char *gl = font8x8_basic[ch < 128 ? ch : '?'];
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                put5(d, wb, x + c, y + r, ((gl[r] >> c) & 1) ? fg : bg);
    }
    return x;
}

uint8_t *render_tab(uint8_t *slot, int page)
{
    return slot + PT_TAB_OFFSET + (unsigned)page * PT_TAB_SIZE;
}

static uint8_t *rect(uint8_t *tab, int i) { return tab + 2 + i * 8; }

void render_copy(uint8_t *tab, int i, unsigned data_off, unsigned vaddr, int wb, int rows, int rb)
{
    uint8_t *r = rect(tab, i);
    r[0] = (uint8_t)(R_COPY | (data_off & 0xFCu));
    r[1] = (uint8_t)(data_off >> 8);
    r[2] = (uint8_t)vaddr;
    r[3] = (uint8_t)(vaddr >> 8);
    r[4] = (uint8_t)(vaddr >> 16);
    r[5] = (uint8_t)(wb & 255);
    r[6] = (uint8_t)rows;
    r[7] = (uint8_t)((rb / 128) | (wb == rb ? R_FULL : 0));
}

void render_fill(uint8_t *tab, int i, uint8_t colour, int x, int y, int w, int h)
{
    uint8_t *r = rect(tab, i);
    r[0] = R_FILL;
    r[1] = colour;
    r[2] = (uint8_t)(x / 2);
    r[3] = (uint8_t)y;
    r[4] = (uint8_t)((w / 2) & 255);
    r[5] = (uint8_t)h;
    r[6] = r[7] = 0;
}

void render_table(uint8_t *tab, int count, bool pal, int mode)
{
    tab[0] = (uint8_t)count;
    tab[1] = (uint8_t)((pal ? T_PAL : 0) | mode << 4);
}

void render_frame(uint8_t *dst, int mode, uint32_t t_ms, uint32_t frame, unsigned fps10)
{
    uint8_t *pal = dst + PT_PAL_OFFSET;
    geom_t g = geom(mode);
    int wb = g.screen == 5 ? g.w / 2 : g.w;
    // the plasma is drawn in full-screen coordinates, so the window shows
    // its middle at the same size
    int ox = g.x0, oy = g.y0;

    if (g.screen == 5)
    {
        for (int y = 0; y < g.h; y++)
        {
            uint8_t *row = dst + y * wb;
            for (int x = 0; x < g.w; x += 2)
            {
                int a = plasma(x + ox, y + oy, t_ms);
                int b = plasma(x + 1 + ox, y + oy, t_ms);
                int ca = 1 + ((a + 512) * 14 >> 10);    // 1..14
                int cb = 1 + ((b + 512) * 14 >> 10);
                row[x >> 1] = (uint8_t)((ca << 4) | cb);
            }
        }
        // palette: 0 black, 1-14 a turning colour wheel, 15 white
        memset(pal, 0, 32);
        unsigned turn = t_ms / 8;
        for (int i = 1; i <= 14; i++)
        {
            int hh = (int)((i * 256 / 14 + turn) & 255);
            int r = hue_r[hh] >> 5, gg = hue_g[hh] >> 5, b = hue_b[hh] >> 5;
            pal[i * 2] = (uint8_t)((r << 4) | b);
            pal[i * 2 + 1] = (uint8_t)gg;
        }
        pal[30] = 0x77;
        pal[31] = 0x07;
    }
    else
    {
        for (int y = 0; y < g.h; y++)
        {
            uint8_t *row = dst + y * wb;
            for (int x = 0; x < g.w; x++)
            {
                int v = plasma(x + ox, y + oy, t_ms);
                int hh = ((v >> 2) + (int)(t_ms / 16)) & 255;
                row[x] = (uint8_t)((hue_g[hh] & 0xE0) | ((hue_r[hh] >> 3) & 0x1C) | (hue_b[hh] >> 6));
            }
        }
        memset(pal, 0, 32);
    }

    // the sweeping bar: once across in 2 s, 4 pixels wide
    int white = g.screen == 5 ? 15 : 0xFF;
    int bx = (int)((t_ms % 2000u) * (unsigned)g.w / 2000u);
    for (int y = 0; y < g.h; y++)
        for (int x = bx; x < bx + 4 && x < g.w; x++)
        {
            if (g.screen == 5) put5(dst, wb, x, y, white);
            else dst[y * wb + x] = (uint8_t)white;
        }

    char line[40];
    const char *name = mode == VM_S5_FULL ? "S5 256X212" : mode == VM_S5_WIN ? "S5 128X106"
                     : mode == VM_S8_WIN ? "S8 128X106" : "S8 256X212";
    if (g.w >= 256) snprintf(line, sizeof line, "PICOTUBE %s %2u.%u FPS", name, fps10 / 10, fps10 % 10);
    else            snprintf(line, sizeof line, "%2u.%u FPS", fps10 / 10, fps10 % 10);
    text(dst, &g, 0, 0, line, white, 0);
    snprintf(line, sizeof line, "%05lu", (unsigned long)(frame % 100000u));
    text(dst, &g, g.w - 40, g.h - 8, line, white, 0);

    unsigned addr = (unsigned)(g.y0 * g.rb + (g.screen == 5 ? g.x0 / 2 : g.x0));
    uint8_t *tab = render_tab(dst, 0);
    render_copy(tab, 0, 0, addr, wb, g.h, g.rb);
    render_table(tab, 1, g.screen == 5, mode);
    memcpy(render_tab(dst, 1), tab, PT_TAB_SIZE);          // the same for every page
    memcpy(render_tab(dst, 2), tab, PT_TAB_SIZE);
}
