// ptvwrite.c - see ptvwrite.h
#include <stdlib.h>
#include <string.h>
#include "ptvwrite.h"

bool ptvw_mode(const char *n, int *screen, int *bw, int *bh)
{
    if (!strcmp(n, "s8")) { *screen = 8; *bw = 128; *bh = 106; return true; }
    if (!strcmp(n, "s5")) { *screen = 5; *bw = 128; *bh = 106; return true; }
    if (!strcmp(n, "s5l")) { *screen = 5; *bw = 192; *bh = 144; return true; }
    return false;
}

static uint32_t pos(ptvw *p) { return (uint32_t)ftell(p->f); }

static void packet(ptvw *p, uint8_t type, const uint8_t *b, size_t n)
{
    uint8_t h[3] = { type, (uint8_t)n, (uint8_t)(n >> 8) };
    fwrite(h, 1, 3, p->f);
    if (n) fwrite(b, 1, n, p->f);
    p->bytes += 3 + n;
}

bool ptvw_open(ptvw *p, const char *path, int screen, int bw, int bh, double fps,
               uint32_t total, unsigned key_ms, const char *title, int bright, int still, bool sound)
{
    memset(p, 0, sizeof *p);
    if (fps <= 0 || (screen != 5 && screen != 8)) return false;
    p->f = fopen(path, "wb");
    if (!p->f) return false;
    p->fps = fps;
    p->key_ms = key_ms ? key_ms : 5000;
    size_t tl = title ? strlen(title) : 0;
    if (tl > 60) tl = 60;
    uint8_t m[15 + 60];
    unsigned f100 = (unsigned)(fps * 100 + 0.5);
    m[0] = 2; m[1] = (uint8_t)screen; m[2] = (uint8_t)bw; m[3] = (uint8_t)bh;
    m[4] = (uint8_t)f100; m[5] = (uint8_t)(f100 >> 8);
    m[6] = (uint8_t)total; m[7] = (uint8_t)(total >> 8); m[8] = (uint8_t)(total >> 16); m[9] = (uint8_t)(total >> 24);
    m[10] = (uint8_t)p->key_ms; m[11] = (uint8_t)(p->key_ms >> 8);
    m[12] = sound ? 1 : 0;
    m[13] = (uint8_t)PTV_AHEAD_MS; m[14] = (uint8_t)(PTV_AHEAD_MS >> 8);
    if (tl) memcpy(m + 15, title, tl);
    p->total = total;
    fwrite("PTV1", 1, 4, p->f);
    packet(p, 'M', m, 15 + tl);
    p->v = vs_new();
    vs_options(p->v, screen, bright);
    vs_still(p->v, still);
    p->cap = vs_max_packet() + 64;
    p->pk = malloc(p->cap);
    p->k_ms = malloc(sizeof *p->k_ms * PTV_MAX_KEYS);
    p->k_pos = malloc(sizeof *p->k_pos * PTV_MAX_KEYS);
    if (!p->v || !p->pk || !p->k_ms || !p->k_pos) { ptvw_close(p); return false; }
    return true;
}

// ---------------------------------------------------------------- the sound
bool ptvw_sound(ptvw *p, const char *path)
{
    p->mp3 = fopen(path, "rb");
    if (!p->mp3) return false;
    // an ID3v2 tag first: past it
    uint8_t h[10];
    if (fread(h, 1, 10, p->mp3) == 10 && !memcmp(h, "ID3", 3))
        fseek(p->mp3, 10 + ((long)(h[6] & 127) << 21 | (long)(h[7] & 127) << 14 | (long)(h[8] & 127) << 7 | (h[9] & 127)), SEEK_SET);
    else fseek(p->mp3, 0, SEEK_SET);
    p->a_ms = 0;
    p->a_end = false;
    return true;
}

// the next MP3 frame into b (its length; 0: the end), its samples and rate
static size_t mp3_frame(FILE *f, uint8_t *b, size_t cap, unsigned *samples, unsigned *rate)
{
    static const unsigned br1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    static const unsigned br2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
    static const unsigned sr[3] = { 44100, 48000, 32000 };
    for (int tries = 0; tries < 65536; tries++)
    {
        int c = fgetc(f);
        if (c == EOF) return 0;
        if (c != 0xFF) continue;
        uint8_t h[4] = { 0xFF };
        if (fread(h + 1, 1, 3, f) != 3) return 0;
        unsigned ver = (h[1] >> 3) & 3, layer = (h[1] >> 1) & 3, bi = h[2] >> 4, si = (h[2] >> 2) & 3, pad = (h[2] >> 1) & 1;
        if ((h[1] & 0xE0) != 0xE0 || ver == 1 || layer != 1 || bi == 0 || bi == 15 || si == 3)
        { fseek(f, -3, SEEK_CUR); continue; }               // not a layer III frame's head
        bool v1 = ver == 3;
        unsigned rate_ = sr[si] >> (v1 ? 0 : ver == 2 ? 1 : 2);
        unsigned bits = (v1 ? br1 : br2)[bi] * 1000;
        unsigned spf = v1 ? 1152 : 576;
        size_t len = (size_t)(spf / 8 * bits / rate_) + pad;
        if (len < 4 || len > cap) { fseek(f, -3, SEEK_CUR); continue; }
        memcpy(b, h, 4);
        if (fread(b + 4, 1, len - 4, f) != len - 4) return 0;
        *samples = spf;
        *rate = rate_;
        return len;
    }
    return 0;
}

// 'A' packets up to the time "upto" (ms)
static void sound_upto(ptvw *p, double upto)
{
    uint8_t a[4 + 4 * 1441];
    while (p->mp3 && !p->a_end && p->a_ms <= upto)
    {
        uint32_t at = pos(p), ms = (uint32_t)(p->a_ms + 0.5);
        size_t n = 4;
        a[0] = (uint8_t)ms; a[1] = (uint8_t)(ms >> 8); a[2] = (uint8_t)(ms >> 16); a[3] = (uint8_t)(ms >> 24);
        // about 100 ms: 4 frames (1152 samples at 44.1 kHz: 26 ms each)
        for (int i = 0; i < 4; i++)
        {
            unsigned spf, rate;
            size_t k = mp3_frame(p->mp3, a + n, sizeof a - n, &spf, &rate);
            if (!k) { p->a_end = true; break; }
            n += k;
            p->a_ms += spf * 1000.0 / rate;
        }
        if (n == 4) break;
        packet(p, 'A', a, n);
        int h = p->a_hist % 64;
        p->a_hist_ms[h] = ms;
        p->a_hist_pos[h] = at;
        p->a_hist++;
    }
}

// where to read from for the key picture at ms: its sound's packet
static uint32_t key_start(ptvw *p, uint32_t ms, uint32_t picture_at)
{
    int from = p->a_hist > 64 ? p->a_hist - 64 : 0;
    for (int i = p->a_hist - 1; i >= from; i--)
        if (p->a_hist_ms[i % 64] <= ms) return p->a_hist_pos[i % 64];
    return picture_at;
}

bool ptvw_picture(ptvw *p, const uint8_t *rgb, int w, int h)
{
    if (!p->f || w < 2 || h < 1 || w > VS_MAX_W || h > VS_MAX_H) return false;
    unsigned ms = (unsigned)(p->pictures * 1000.0 / p->fps + 0.5);
    sound_upto(p, ms + PTV_AHEAD_MS);
    bool key = ms >= p->next_key;
    if (key) { vs_force_key(p->v); p->next_key = ms + p->key_ms; }
    uint32_t at = pos(p);
    // the limit: a picture's share of the second; in debt, the one before again
    const uint8_t *src = rgb;
    size_t n = (size_t)w * h * 3;
    if (p->max_bps > 0)
    {
        p->budget += p->max_bps / p->fps;
        if (p->budget > p->max_bps * 0.25) p->budget = p->max_bps * 0.25;
        if (p->budget < 0 && !key && p->held && p->held_n == n) { src = p->held; p->held_pics++; }
    }
    size_t k = vs_encode(p->v, src, w, h, ms, p->pk, p->cap);
    if (key && p->keys < PTV_MAX_KEYS)
    {
        p->k_ms[p->keys] = ms;
        p->k_pos[p->keys] = p->mp3 ? key_start(p, ms, at) : at;
        p->keys++;
    }
    if (fwrite(p->pk, 1, k, p->f) != k) return false;
    p->bytes += k;
    p->pictures++;
    if (p->max_bps > 0)
    {
        p->budget -= (double)(pos(p) - at) + (double)(at - p->a_mark);   // (its sound too)
        p->a_mark = pos(p);
        if (src == rgb)
        {
            if (p->held_n != n) { free(p->held); p->held = malloc(n); p->held_n = p->held ? n : 0; }
            if (p->held) memcpy(p->held, rgb, n);
        }
    }
    return true;
}

void ptvw_note(ptvw *p, unsigned snd_kbps, unsigned limit_kbs, int bright)
{
    uint8_t n[8] = { 1, (uint8_t)snd_kbps, (uint8_t)(snd_kbps >> 8), (uint8_t)limit_kbs, (uint8_t)(limit_kbs >> 8), 0, 0, (uint8_t)(int8_t)bright };
    p->n_at = (long)pos(p) + 3 + 5;
    packet(p, 'N', n, sizeof n);
}

void ptvw_source(ptvw *p, const char *url)
{
    size_t n = strlen(url);
    if (n > 239) n = 239;
    packet(p, 'U', (const uint8_t *)url, n);
}

bool ptvw_info(FILE *f, ptv_info *i)
{
    memset(i, 0, sizeof *i);
    uint8_t h[4 + 3 + 255 + 3 + 8 + 3 + 240];
    size_t n = fread(h, 1, sizeof h, f);
    if (n < 4 + 3 + 15 || memcmp(h, "PTV1", 4) || h[4] != 'M') return false;
    size_t ml = (size_t)h[5] | (size_t)h[6] << 8;
    const uint8_t *m = h + 7;
    i->screen = m[1]; i->bw = m[2]; i->bh = m[3];
    i->ms = (uint32_t)m[6] | (uint32_t)m[7] << 8 | (uint32_t)m[8] << 16 | (uint32_t)m[9] << 24;
    const uint8_t *q = h + 7 + ml;
    if (7 + ml + 3 + 8 <= n && q[0] == 'N' && q[1] >= 8 && q[3] == 1)
    {
        i->note = true;
        i->snd_kbps = (unsigned)q[4] | (unsigned)q[5] << 8;
        i->limit_kbs = (unsigned)q[6] | (unsigned)q[7] << 8;
        i->avg_kbs = (unsigned)q[8] | (unsigned)q[9] << 8;
        i->bright = (int8_t)q[10];
        // (then perhaps where it came from)
        const uint8_t *u = q + 3 + (q[1] | q[2] << 8);
        if ((size_t)(u - h) + 3 <= n && u[0] == 'U')
        {
            size_t ul = (size_t)u[1] | (size_t)u[2] << 8;
            if (ul < sizeof i->src && (size_t)(u - h) + 3 + ul <= n) { memcpy(i->src, u + 3, ul); i->src[ul] = 0; }
        }
    }
    return true;
}

unsigned ptvw_mp3_kbps(const char *mp3)
{
    static const unsigned rate[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    FILE *f = fopen(mp3, "rb");
    if (!f) return 0;
    uint8_t b[4096];
    size_t n = fread(b, 1, sizeof b, f), i = 0;
    fclose(f);
    if (n > 10 && !memcmp(b, "ID3", 3)) i = 10 + ((size_t)(b[6] & 127) << 21 | (size_t)(b[7] & 127) << 14 | (size_t)(b[8] & 127) << 7 | (b[9] & 127));
    for (; i + 3 < n; i++)
        if (b[i] == 0xFF && (b[i + 1] & 0xFE) == 0xFA) return rate[b[i + 2] >> 4];   // (MPEG-1 layer III)
    return 0;
}

void ptvw_limit(ptvw *p, unsigned kb_s)
{
    p->max_bps = kb_s * 1024.0;
    p->budget = p->max_bps * 0.25;
    p->a_mark = pos(p);
}

bool ptvw_close(ptvw *p)
{
    bool ok = true;
    if (p->f)
    {
        sound_upto(p, 1e12);
        // the index, then where it is
        uint32_t kat = pos(p);
        size_t n = 2 + (size_t)p->keys * 8;
        uint8_t *k = malloc(n);
        if (k && n < 65536)
        {
            k[0] = (uint8_t)p->keys; k[1] = (uint8_t)(p->keys >> 8);
            for (int i = 0; i < p->keys; i++)
            {
                uint8_t *e = k + 2 + i * 8;
                e[0] = (uint8_t)p->k_ms[i]; e[1] = (uint8_t)(p->k_ms[i] >> 8); e[2] = (uint8_t)(p->k_ms[i] >> 16); e[3] = (uint8_t)(p->k_ms[i] >> 24);
                e[4] = (uint8_t)p->k_pos[i]; e[5] = (uint8_t)(p->k_pos[i] >> 8); e[6] = (uint8_t)(p->k_pos[i] >> 16); e[7] = (uint8_t)(p->k_pos[i] >> 24);
            }
            packet(p, 'K', k, n);
            uint8_t z[4] = { (uint8_t)kat, (uint8_t)(kat >> 8), (uint8_t)(kat >> 16), (uint8_t)(kat >> 24) };
            packet(p, 'Z', z, 4);
        }
        free(k);
        // the note's average: KB a second (the whole over its length)
        if (p->n_at && p->total)
        {
            uint32_t all = pos(p), avg = (uint32_t)((uint64_t)all * 1000u / p->total / 1024u);
            uint8_t a2[2] = { (uint8_t)avg, (uint8_t)(avg >> 8) };
            fflush(p->f);
            if (!fseek(p->f, p->n_at, SEEK_SET)) fwrite(a2, 1, 2, p->f);
            fseek(p->f, 0, SEEK_END);
        }
        ok = !ferror(p->f) && fclose(p->f) == 0;
    }
    if (p->mp3) fclose(p->mp3);
    if (p->v) vs_free(p->v);
    free(p->pk); free(p->k_ms); free(p->k_pos); free(p->held);
    p->held = NULL;
    p->held_n = 0;
    p->f = NULL; p->v = NULL; p->pk = NULL; p->mp3 = NULL; p->k_ms = p->k_pos = NULL;
    return ok;
}
