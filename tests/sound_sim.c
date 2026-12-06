// PicoTube - tests/sound_sim.c - a movie's sound in the simulator: no sound,
// only its clock (running from when it opened; pause and seek as the real one)
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sound.h"

uint32_t plat_ms(void);
static int open_, paused, stream_;
// a stream (the movie's 'A' packets): its clock runs while there is sound fed
// (128 kbit/s, ~16 bytes a ms, from the first frame's head), never past it
static uint32_t fed, kbps = 128, ring_t0;
static bool fed_end;
static uint32_t used_ms(void);
static uint32_t fed_ms(void);
static int32_t offset, paused_at;
static uint32_t t0;
static int vol = -1;

bool snd_init(void) { return true; }
bool snd_open(const char *path, uint32_t *total_s)
{
    FILE *f = NULL;
    char h[600];
    snprintf(h, sizeof h, "%s%s", getenv("SIM_SD") ? getenv("SIM_SD") : "sd", path + 2);
    f = fopen(h, "rb");
    if (!f) return false;
    fclose(f);
    if (total_s) *total_s = 0;
    open_ = 1; paused = 0; offset = 0; t0 = plat_ms();
    return true;
}
void snd_close(void) { open_ = 0; stream_ = 0; }
// the spectrum gets a made-up sound while something plays: a tone gliding up
// and down and a beat of noise twice a second
#include <math.h>
#include "pva/pva_internal.h"
uint32_t pva_hal_millis(void) { return plat_ms(); }
void snd_pump(void)
{
    static uint32_t last;
    static double ph;
    static uint32_t rn = 1;
    uint32_t now = plat_ms();
    if (!open_ || paused || now - last < 10) return;
    uint32_t n = (now - last) * 44u;
    if (n > 2048) n = 2048;
    last = now;
    static int16_t pcm[4096];
    for (uint32_t i = 0; i < n; i++)
    {
        double t = now / 1000.0;
        double f = 300.0 * pow(2.0, 3.0 * (0.5 + 0.5 * sin(t * 0.7)));
        ph += 2 * M_PI * f / 44100.0;
        rn = rn * 1103515245u + 12345u;
        double beat = fmod(t, 0.5) < 0.08 ? ((int)(rn >> 16) % 20000) : 0;
        int v = (int)(9000 * sin(ph) + beat);
        pcm[2 * i] = pcm[2 * i + 1] = (int16_t)v;
    }
    pva_viz_feed(pcm, n, 44100);
}
int32_t snd_ms(void)
{
    if (!open_) return -1;
    if (stream_)
    {
        if (fed_end && fed && used_ms() >= fed_ms()) return -1;
        return offset + (int32_t)used_ms();
    }
    if (paused) return paused_at;
    return offset + (int32_t)(plat_ms() - t0);
}
void snd_pause(bool on)
{
    if (stream_)
    {
        if (on && !paused) { paused_at = snd_ms(); paused = 1; }
        else if (!on && paused) { uint32_t u = (uint32_t)(paused_at - offset); paused = 0; t0 = plat_ms() - u; }
        return;
    }
    if (on && !paused) { paused_at = snd_ms(); paused = 1; }
    else if (!on && paused) { offset = paused_at; t0 = plat_ms(); paused = 0; }
}
void snd_seek(uint32_t ms) { offset = (int32_t)(ms / 1000u * 1000u); t0 = plat_ms(); paused = 0; }
void snd_volume(int v) { vol = v; }

static uint32_t fed_ms(void) { return (uint32_t)((uint64_t)fed * 8u / kbps); }
static bool aac_;
bool snd_open_stream(uint32_t base_ms, bool aac)
{
    aac_ = aac;
    if (aac) kbps = 128;                    // (AAC: no rate in its frames; YouTube's is 128 kbit/s)
    open_ = 1; stream_ = 1; paused = 0; fed = 0; fed_end = false;
    offset = (int32_t)base_ms; t0 = plat_ms(); ring_t0 = 0;
    return true;
}
size_t snd_room(void)
{
    if (!stream_) return 0;
    uint32_t inbuf = fed - (uint32_t)((uint64_t)used_ms() * kbps / 8u);
    return inbuf >= SND_RING ? 0 : SND_RING - inbuf;
}
void snd_feed(const uint8_t *p, size_t n)
{
    if (!fed && n >= 3 && p[0] == 0xFF && !aac_)
    {
        static const unsigned br[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
        unsigned b = br[p[2] >> 4];
        if (b) kbps = b;
    }
    if (!fed) t0 = plat_ms();            // (the sound starts with its first bytes)
    fed += (uint32_t)n;
}
void snd_feed_end(void) { fed_end = true; }
// ms of sound played since the start (not past what was fed)
static uint32_t used_ms(void)
{
    if (!fed) return 0;
    uint32_t t = paused ? (uint32_t)(paused_at - offset) : plat_ms() - t0;
    uint32_t f = fed_ms();
    return t > f ? f : t;
}
