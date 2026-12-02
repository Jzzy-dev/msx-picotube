// vstream.c - the PC's screen for PicoTube on the MSX (see vstream.h)
//
// Contrast: the darkest and lightest bits of each picture are stretched to
// black and white (smoothly, at most twice), dark pictures lifted a little;
// a brightness setting on top.
// SCREEN 5 colours: a median cut of the picture's colours (4 bits a channel)
// gives 14 MSX colours, with black and white (for PicoTube's text). The
// palette is kept while it still fits (a new one only when it is clearly
// better: a scene change), so still parts keep their bytes and are not sent
// again. Each colour of the 4096 is drawn as a mix of the two palette colours
// nearest to it, by a 4 x 4 ordered (Bayer) pattern that stays put on the
// screen: still parts do not flicker or change.
// SCREEN 8: its fixed 3-3-2 colours, each channel dithered the same way.
// Still: a pixel keeps its colour while it is close enough (vs_still).
// The part that moves: see vs_crop_feed.
#include "vstream.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define NB      4096
#define PKT_MAX (3 + 7 + VS_MAX_BYTES + VS_MAX_BYTES / 64 + 64)

static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
static const int WR = 3, WG = 4, WB = 2;

struct vstream
{
    uint8_t pal[16][3];         // 0..7 each
    bool have_pal, pal_sent;
    uint8_t lut1[NB], lut2[NB], thr[NB];
    uint8_t prev[VS_MAX_BYTES], cur[VS_MAX_BYTES];
    uint8_t lv[VS_MAX_W * VS_MAX_H * 3];    // the picture after the contrast
    int pw, ph, ps;             // the last picture's size and screen (0: none)
    bool key;
    uint32_t hist[NB];
    int since_pal;
    int screen, bright, still;
    int lo16, hi16;             // the contrast's ends, x 16 (smoothed)
    bool lv_init;
};

vstream *vs_new(void)
{
    vstream *v = calloc(1, sizeof(vstream));
    if (v) v->screen = 5;
    return v;
}
void vs_free(vstream *v) { free(v); }
void vs_force_key(vstream *v) { v->key = true; }
size_t vs_max_packet(void) { return PKT_MAX + 3 + 32; }

void vs_still(vstream *v, int still) { v->still = still < 0 ? 0 : still > 3 ? 3 : still; }

void vs_options(vstream *v, int screen, int bright)
{
    v->screen = screen == 8 ? 8 : 5;
    v->bright = bright < -2 ? -2 : bright > 3 ? 3 : bright;
}

void vs_fit(int sw, int sh, int bw, int bh, int *w, int *h)
{
    if (bw > VS_MAX_W) bw = VS_MAX_W;
    if (bh > VS_MAX_H) bh = VS_MAX_H;
    if (sw <= 0 || sh <= 0) { *w = bw & ~3; *h = (bh * 3 / 4) & ~1; return; }
    int ww = bw, hh = (int)((long)bw * sh / sw);
    if (hh > bh) { hh = bh; ww = (int)((long)bh * sw / sh); }
    ww &= ~3;
    hh &= ~1;
    if (ww < 16) ww = 16;
    if (hh < 8) hh = 8;
    *w = ww;
    *h = hh;
}

// ---------------------------------------------------------------- contrast
// The darkest and lightest half percent of the picture's channels become 0
// and 255 (at most twice the contrast, so noise stays down; all channels
// alike, so colours keep their hue and do not clip), changing
// smoothly from picture to picture; a dark picture is lifted a little more,
// and the brightness setting bends it further.
static void levels(vstream *v, const uint8_t *in, int n)
{
    uint32_t hy[256];
    memset(hy, 0, sizeof hy);
    for (int i = 0; i < n * 3; i++) hy[in[i]]++;         // the three channels together: none clips
    uint32_t cut = (uint32_t)n * 3 / 200, acc = 0;
    int lo = 0, hi = 255;
    for (lo = 0; lo < 255; lo++) { acc += hy[lo]; if (acc > cut) break; }
    acc = 0;
    for (hi = 255; hi > 0; hi--) { acc += hy[hi]; if (acc > cut) break; }
    if (!v->lv_init) { v->lo16 = lo * 16; v->hi16 = hi * 16; v->lv_init = true; }
    else
    {
        v->lo16 += (lo * 16 - v->lo16) / 4;
        v->hi16 += (hi * 16 - v->hi16) / 4;
    }
    int L = v->lo16 / 16, H = v->hi16 / 16;
    if (H - L < 128)                            // at most 2 x
    {
        int mid = (L + H) / 2;
        L = mid - 64;
        H = mid + 64;
        if (L < 0) { H -= L; L = 0; }
        if (H > 255) { L -= H - 255; H = 255; }
    }
    // the mean after the stretch: dark pictures get lifted
    uint64_t sum = 0;
    for (int i = 0; i < 256; i++)
    {
        int y = (i - L) * 255 / (H - L);
        sum += (uint64_t)(y < 0 ? 0 : y > 255 ? 255 : y) * hy[i];
    }
    int mean = n ? (int)(sum / ((uint64_t)n * 3)) : 128;
    double g = pow(0.85, v->bright);
    if (mean < 60) g *= 0.75;
    else if (mean < 90) g *= 0.87;
    uint8_t lut[256];
    for (int i = 0; i < 256; i++)
    {
        double x = (double)(i - L) / (H - L);
        if (x < 0) x = 0;
        if (x > 1) x = 1;
        lut[i] = (uint8_t)(255.0 * pow(x, g) + 0.5);
    }
    for (int i = 0; i < n * 3; i++) v->lv[i] = lut[in[i]];
}

// ---------------------------------------------------------------- colours
static int c8(int c3) { return c3 * 255 / 7; }
static int b8(int b4) { return b4 * 17; }        // a bin's channel, 0..255

static long dist(const int a[3], const int b[3])
{
    long r = a[0] - b[0], g = a[1] - b[1], bl = a[2] - b[2];
    return WR * r * r + WG * g * g + WB * bl * bl;
}

static void bin_rgb(int b, int c[3]) { c[0] = b8(b >> 8); c[1] = b8((b >> 4) & 15); c[2] = b8(b & 15); }

typedef struct { int lo[3], hi[3]; uint32_t n; } box_t;

// median cut over the histogram: up to 16 colours (0..7 a channel)
static int median_cut(const uint32_t *hist, uint8_t out[16][3], int want)
{
    static uint16_t bins[NB];
    int nb = 0;
    for (int b = 0; b < NB; b++) if (hist[b]) bins[nb++] = (uint16_t)b;
    if (!nb) { memset(out, 0, 16 * 3); return 1; }
    typedef struct { int a, z; } span_t;     // bins[a..z)
    span_t sp[16];
    int ns = 1;
    sp[0].a = 0; sp[0].z = nb;
    while (ns < want)
    {
        // the span with the most pixels times its widest channel
        int best = -1, bch = 0;
        long bscore = 0;
        for (int s = 0; s < ns; s++)
        {
            if (sp[s].z - sp[s].a < 2) continue;
            int lo[3] = { 15, 15, 15 }, hi[3] = { 0, 0, 0 };
            uint64_t n = 0;
            for (int i = sp[s].a; i < sp[s].z; i++)
            {
                int b = bins[i], c[3] = { b >> 8, (b >> 4) & 15, b & 15 };
                for (int k = 0; k < 3; k++) { if (c[k] < lo[k]) lo[k] = c[k]; if (c[k] > hi[k]) hi[k] = c[k]; }
                n += hist[b];
            }
            static const int wk[3] = { WR, WG, WB };
            for (int k = 0; k < 3; k++)
            {
                long sc = (long)((hi[k] - lo[k]) * wk[k]) * (long)(n > 1000000 ? 1000000 : n);
                if (hi[k] > lo[k] && sc > bscore) { bscore = sc; best = s; bch = k; }
            }
        }
        if (best < 0) break;
        // sort the span's bins on that channel, split at the pixels' middle
        int a = sp[best].a, z = sp[best].z, sh = bch == 0 ? 8 : bch == 1 ? 4 : 0;
        {
            static uint16_t tmp[NB];             // counting sort: 16 values
            int cnt[17] = { 0 };
            for (int i = a; i < z; i++) cnt[((bins[i] >> sh) & 15) + 1]++;
            for (int k = 0; k < 16; k++) cnt[k + 1] += cnt[k];
            for (int i = a; i < z; i++) tmp[cnt[(bins[i] >> sh) & 15]++] = bins[i];
            memcpy(bins + a, tmp, (size_t)(z - a) * sizeof bins[0]);
        }
        uint64_t tot = 0, acc = 0;
        for (int i = a; i < z; i++) tot += hist[bins[i]];
        int m = a + 1;
        for (int i = a; i < z - 1; i++)
        {
            acc += hist[bins[i]];
            if (acc * 2 >= tot) { m = i + 1; break; }
        }
        sp[ns].a = m; sp[ns].z = z;
        sp[best].z = m;
        ns++;
    }
    for (int s = 0; s < ns; s++)
    {
        uint64_t n = 0, sum[3] = { 0, 0, 0 };
        for (int i = sp[s].a; i < sp[s].z; i++)
        {
            int c[3];
            bin_rgb(bins[i], c);
            for (int k = 0; k < 3; k++) sum[k] += (uint64_t)c[k] * hist[bins[i]];
            n += hist[bins[i]];
        }
        for (int k = 0; k < 3; k++) out[s][k] = (uint8_t)(n ? (sum[k] / n * 7 + 127) / 255 : 0);
    }
    for (int s = ns; s < want; s++) memcpy(out[s], out[0], 3);
    return ns;
}

static uint64_t pal_error(const uint32_t *hist, uint8_t pal[16][3])
{
    int p[16][3];
    for (int i = 0; i < 16; i++) for (int k = 0; k < 3; k++) p[i][k] = c8(pal[i][k]);
    uint64_t e = 0;
    for (int b = 0; b < NB; b++)
    {
        if (!hist[b]) continue;
        int c[3];
        bin_rgb(b, c);
        long best = 0x7FFFFFFF;
        for (int i = 0; i < 16; i++) { long d = dist(c, p[i]); if (d < best) best = d; }
        e += (uint64_t)best * hist[b];
    }
    return e;
}

static void make_lut(vstream *v)
{
    int p[16][3];
    for (int i = 0; i < 16; i++) for (int k = 0; k < 3; k++) p[i][k] = c8(v->pal[i][k]);
    for (int b = 0; b < NB; b++)
    {
        int c[3];
        bin_rgb(b, c);
        int i1 = 0;
        long d1 = 0x7FFFFFFF;
        for (int i = 0; i < 16; i++) { long d = dist(c, p[i]); if (d < d1) { d1 = d; i1 = i; } }
        // the second: the colour whose mix with the first comes closest
        int i2 = i1;
        double bt = 0, bres = (double)d1;
        // black and white (0, 15) are there for the text: mixed in only for greys
        int sat = abs(c[0] - c[1]) + abs(c[1] - c[2]) + abs(c[0] - c[2]);
        for (int j = 0; j < 16; j++)
        {
            if (j == i1) continue;
            if ((j == 0 || j == 15) && sat > 60 && i1 != 0 && i1 != 15) continue;
            double e[3], f[3], ef = 0, ee = 0;
            static const int wk[3] = { WR, WG, WB };
            for (int k = 0; k < 3; k++) { e[k] = p[j][k] - p[i1][k]; f[k] = c[k] - p[i1][k]; ef += wk[k] * e[k] * f[k]; ee += wk[k] * e[k] * e[k]; }
            if (ee <= 0) continue;
            double t = ef / ee;
            if (t <= 0.03) continue;
            if (t > 1) t = 1;
            double res = 0;
            for (int k = 0; k < 3; k++) { double r = f[k] - t * e[k]; res += wk[k] * r * r; }
            if (res < bres) { bres = res; bt = t; i2 = j; }
        }
        v->lut1[b] = (uint8_t)i1;
        v->lut2[b] = (uint8_t)i2;
        int th = (int)(bt * 16 + 0.5);
        v->thr[b] = (uint8_t)(th > 16 ? 16 : th);
    }
}

// ---------------------------------------------------------------- packets
static size_t put_hdr(uint8_t *o, char t, size_t len)
{
    o[0] = (uint8_t)t;
    o[1] = (uint8_t)len;
    o[2] = (uint8_t)(len >> 8);
    return 3;
}

static size_t pal_packet(vstream *v, uint8_t *o)
{
    size_t n = put_hdr(o, 'P', 32);
    for (int i = 0; i < 16; i++)
    {
        o[n++] = (uint8_t)((v->pal[i][0] << 4) | v->pal[i][2]);
        o[n++] = v->pal[i][1];
    }
    return n;
}

// the delta code of cur against prev (n bytes)
static size_t delta(const uint8_t *cur, const uint8_t *prev, size_t n, uint8_t *o)
{
    size_t i = 0, k = 0;
    while (i < n)
    {
        if (cur[i] == prev[i])
        {
            size_t s = 1;
            while (i + s < n && s < 128 && cur[i + s] == prev[i + s]) s++;
            o[k++] = (uint8_t)(s - 1);
            i += s;
            continue;
        }
        size_t r = 1;
        while (i + r < n && r < 65 && cur[i + r] == cur[i]) r++;
        if (r >= 3)
        {
            o[k++] = (uint8_t)(0xC0 + r - 2);
            o[k++] = cur[i];
            i += r;
            continue;
        }
        // literal: until a stay of 2, a run of 3, or 64 bytes
        size_t j = i;
        while (j < n && j - i < 64)
        {
            if (j + 1 < n && cur[j] == prev[j] && cur[j + 1] == prev[j + 1]) break;
            if (j + 2 < n && cur[j] == cur[j + 1] && cur[j] == cur[j + 2]) break;
            j++;
        }
        if (j == i) j = i + 1;
        o[k++] = (uint8_t)(0x80 + (j - i) - 1);
        memcpy(o + k, cur + i, j - i);
        k += j - i;
        i = j;
    }
    return k;
}

static inline int q8(int val, int levels, int d)
{
    int t = val * levels, q = t / 255, f = t % 255;
    if (f * 32 > (2 * d + 1) * 255) q++;
    return q > levels ? levels : q;
}

size_t vs_encode(vstream *v, const uint8_t *rgb_in, int w, int h, uint32_t ms, uint8_t *out, size_t cap)
{
    bool s8 = v->screen == 8;
    size_t n = s8 ? (size_t)w * h : (size_t)w / 2 * h;
    if (w < 2 || h < 1 || w > VS_MAX_W || h > VS_MAX_H || n > VS_MAX_BYTES || cap < vs_max_packet()) return 0;
    size_t o = 0;
    levels(v, rgb_in, w * h);
    const uint8_t *rgb = v->lv;
    // "still": a pixel keeps its colour while that colour is still close to
    // it (each channel within the tolerance): small changes (noise, the
    // file's compression, slow drifts) send nothing
    static const int tol_rg[4] = { 0, 24, 36, 52 }, tol_b[4] = { 0, 56, 80, 110 };
    bool keep = v->still > 0 && w == v->pw && h == v->ph && v->screen == v->ps && !v->key;
    int trg = tol_rg[v->still], tb = tol_b[v->still];

    if (s8)
    {
        // SCREEN 8: GGGRRRBB, each channel dithered on its own
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const uint8_t *p = rgb + ((size_t)y * w + x) * 3;
                int d = bayer[y & 3][x & 3];
                if (keep)
                {
                    int o8 = v->prev[y * w + x];
                    int pr = ((o8 >> 2) & 7) * 255 / 7, pg = (o8 >> 5) * 255 / 7, pb = (o8 & 3) * 255 / 3;
                    if (abs(p[0] - pr) <= trg && abs(p[1] - pg) <= trg && abs(p[2] - pb) <= tb)
                    {
                        v->cur[y * w + x] = (uint8_t)o8;
                        continue;
                    }
                }
                v->cur[y * w + x] = (uint8_t)(q8(p[1], 7, d) << 5 | q8(p[0], 7, d) << 2 | q8(p[2], 3, d));
            }
    }
    else
    {
        // the palette
        memset(v->hist, 0, sizeof v->hist);
        for (int i = 0; i < w * h; i++)
        {
            const uint8_t *p = rgb + i * 3;
            v->hist[(p[0] >> 4) << 8 | (p[1] >> 4) << 4 | (p[2] >> 4)]++;
        }
        // 0 black and 15 white stay (PicoTube writes its text with them); the
        // picture's own 14 in between
        uint8_t np[16][3], cut[16][3];
        median_cut(v->hist, cut, 14);
        memset(np[0], 0, 3);
        memcpy(np[1], cut, 14 * 3);
        np[15][0] = np[15][1] = np[15][2] = 7;
        v->since_pal++;
        bool change = !v->have_pal || v->ps != 5 || v->key;     // (a key frame: its palette with it)
        if (!change)
        {
            uint64_t ec = pal_error(v->hist, v->pal), en = pal_error(v->hist, np);
            if (en * 10 < ec * 4) change = true;                            // a new scene
            else if (v->since_pal >= 12 && en * 4 < ec * 3) change = true;  // clearly better
        }
        if (change)
        {
            keep = false;                       // (the old colours mean something else now)
            memcpy(v->pal, np, sizeof np);
            v->have_pal = true;
            v->since_pal = 0;
            make_lut(v);
            o += pal_packet(v, out + o);
        }

        // the picture in palette colours
        int wb = w / 2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x += 2)
            {
                uint8_t px[2];
                for (int k = 0; k < 2; k++)
                {
                    const uint8_t *p = rgb + ((size_t)y * w + x + k) * 3;
                    if (keep)
                    {
                        int o5 = k ? v->prev[y * wb + x / 2] & 15 : v->prev[y * wb + x / 2] >> 4;
                        int pr = v->pal[o5][0] * 255 / 7, pg = v->pal[o5][1] * 255 / 7, pb = v->pal[o5][2] * 255 / 7;
                        if (abs(p[0] - pr) <= trg && abs(p[1] - pg) <= trg && abs(p[2] - pb) <= trg)
                        {
                            px[k] = (uint8_t)o5;
                            continue;
                        }
                    }
                    int b = (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | (p[2] >> 4);
                    px[k] = bayer[y & 3][(x + k) & 3] < v->thr[b] ? v->lut2[b] : v->lut1[b];
                }
                v->cur[y * wb + x / 2] = (uint8_t)(px[0] << 4 | px[1]);
            }
    }

    bool key = v->key || w != v->pw || h != v->ph || v->screen != v->ps;
    static const uint8_t zero[VS_MAX_BYTES];
    size_t at = o;
    o += 3;
    out[o++] = (uint8_t)((key ? 1 : 0) | (s8 ? 2 : 0));
    out[o++] = (uint8_t)w;
    out[o++] = (uint8_t)h;
    out[o++] = (uint8_t)ms; out[o++] = (uint8_t)(ms >> 8); out[o++] = (uint8_t)(ms >> 16); out[o++] = (uint8_t)(ms >> 24);
    o += delta(v->cur, key ? zero : v->prev, n, out + o);
    put_hdr(out + at, 'F', o - at - 3);
    memcpy(v->prev, v->cur, n);
    v->pw = w;
    v->ph = h;
    v->ps = v->screen;
    v->key = false;
    return o;
}

size_t vs_info(const char *text, uint8_t *out, size_t cap)
{
    size_t l = strlen(text);
    if (l > 127) l = 127;
    if (cap < l + 3) return 0;
    put_hdr(out, 'I', l);
    memcpy(out + 3, text, l);
    return l + 3;
}

// ---------------------------------------------------------------- decoder
bool vs_decode(vs_dec *d, uint8_t type, const uint8_t *p, size_t n)
{
    if (type == 'P')
    {
        if (n != 32) return false;
        memcpy(d->pal, p, 32);
        return true;
    }
    if (type == 'I')
    {
        if (n > sizeof d->info - 1) n = sizeof d->info - 1;
        memcpy(d->info, p, n);
        d->info[n] = 0;
        return true;
    }
    if (type != 'F') return true;           // (unknown: skipped)
    if (n < 7) return false;
    int w = p[1], h = p[2], scr = (p[0] & 2) ? 8 : 5;
    size_t total = scr == 8 ? (size_t)w * h : (size_t)w / 2 * h, i = 0, k = 7;
    if (w < 2 || w > VS_MAX_W || (w & 1) || h < 1 || h > VS_MAX_H || total > VS_MAX_BYTES) return false;
    if ((p[0] & 1) || w != d->w || h != d->h || scr != d->screen) memset(d->fb, 0, sizeof d->fb);
    d->w = w;
    d->h = h;
    d->screen = scr;
    d->ms = (uint32_t)p[3] | (uint32_t)p[4] << 8 | (uint32_t)p[5] << 16 | (uint32_t)p[6] << 24;
    while (k < n)
    {
        uint8_t t = p[k++];
        if (t < 0x80) i += (size_t)t + 1;
        else if (t < 0xC0)
        {
            size_t l = (size_t)t - 0x7F;
            if (k + l > n || i + l > total) return false;
            memcpy(d->fb + i, p + k, l);
            k += l;
            i += l;
        }
        else
        {
            size_t l = (size_t)t - 0xBE;
            if (k >= n || i + l > total) return false;
            memset(d->fb + i, p[k++], l);
            i += l;
        }
        if (i > total) return false;
    }
    if (i != total) return false;
    d->pictures++;
    return true;
}

// ---------------------------------------------------------------- the part that moves
// Each cell of the small picture keeps how often it changed lately (slowly
// forgotten: a few seconds). The rows and columns with enough such cells give
// the part; it is taken once it has stayed the same for a while, and only
// when it is a real part of the source (not a mouse pointer).
void vs_crop_reset(vs_crop *c) { memset(c, 0, sizeof *c); }

void vs_crop_feed(vs_crop *c, const uint8_t *rgb, int aw, int ah)
{
    if (aw < 4 || ah < 4 || aw > 64 || ah > 64) return;
    if (aw != c->aw || ah != c->ah)
    {
        vs_crop_reset(c);
        c->aw = aw;
        c->ah = ah;
        memcpy(c->prev, rgb, (size_t)aw * ah * 3);
        c->feeds = 1;
        return;
    }
    for (int i = 0; i < aw * ah; i++)
    {
        const uint8_t *a = rgb + i * 3, *b = c->prev + i * 3;
        int d = abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]);
        int act = c->act[i] - c->act[i] / 64 + (d > 9 ? 32 : 0);     // (still parts of a PC screen change by 0)
        c->act[i] = (uint16_t)(act > 4000 ? 4000 : act);
    }
    memcpy(c->prev, rgb, (size_t)aw * ah * 3);
    if (++c->feeds < 12) return;

    int rows[64], cols[64];
    memset(rows, 0, sizeof rows);
    memset(cols, 0, sizeof cols);
    for (int y = 0; y < ah; y++)
        for (int x = 0; x < aw; x++)
            if (c->act[y * aw + x] >= 128) { rows[y]++; cols[x]++; }
    int rmin = aw / 16 < 2 ? 2 : aw / 16, cmin = ah / 16 < 2 ? 2 : ah / 16;
    int b[4] = { -1, -1, -1, -1 };
    for (int x = 0; x < aw; x++) if (cols[x] >= cmin) { if (b[0] < 0) b[0] = x; b[2] = x; }
    for (int y = 0; y < ah; y++) if (rows[y] >= rmin) { if (b[1] < 0) b[1] = y; b[3] = y; }
    if (b[0] < 0 || b[1] < 0) return;
    if ((b[2] - b[0] + 1) * (b[3] - b[1] + 1) * 100 < aw * ah * 12) return;
    // a video's shape: square to 2.6:1 (the cells are about square)
    int bwc = b[2] - b[0] + 1, bhc = b[3] - b[1] + 1;
    if (bwc < bhc || bwc * 10 > bhc * 26) return;
    // the same as before: within 2 cells or 8% (the edges wobble a little)
    int tx = aw * 8 / 100 < 2 ? 2 : aw * 8 / 100, ty = ah * 8 / 100 < 2 ? 2 : ah * 8 / 100;
    bool same = true;
    for (int k = 0; k < 4; k++) if (abs(b[k] - c->cand[k]) > (k & 1 ? ty : tx)) same = false;
    if (!same) { memcpy(c->cand, b, sizeof b); c->stable = 0; return; }
    for (int k = 0; k < 4; k++)                 // widest of the two
        c->cand[k] = (k < 2) ? (b[k] < c->cand[k] ? b[k] : c->cand[k]) : (b[k] > c->cand[k] ? b[k] : c->cand[k]);
    if (++c->stable < 6) return;
    bool differs = !c->have;
    for (int k = 0; k < 4; k++) if (abs(c->cand[k] - c->box[k]) > (k & 1 ? ty : tx)) differs = true;
    if (differs) { memcpy(c->box, c->cand, sizeof c->box); c->have = true; }
}

bool vs_crop_get(const vs_crop *c, int r[4])
{
    if (!c->have || c->aw < 4 || c->ah < 4) return false;
    r[0] = c->box[0] * 1000 / c->aw;
    r[1] = c->box[1] * 1000 / c->ah;
    r[2] = (c->box[2] + 1) * 1000 / c->aw;
    r[3] = (c->box[3] + 1) * 1000 / c->ah;
    if ((r[2] - r[0]) * (r[3] - r[1]) >= 950000) return false;   // (the whole, near enough)
    return true;
}
