// PicoTube - sound_pico.c - a movie's sound on the cartridge (see sound.h)
//
// PicoAmp's decoder (pva/, Jzzy) and I2S output (audio/audio_hal.c), as
// PicoSing uses them. The clock: the sound starts when the first decoded
// buffer goes to the I2S output; from then on it is the time since, held
// back to what was decoded (a slow card never runs the picture ahead).
#include <string.h>
#include "pico/stdlib.h"
#include "sound.h"
#include "pva/pva_internal.h"
#include "audio/audio_hal.h"

static bool ok, playing, ended, paused;
static int32_t offset_ms, paused_at, base_ms;

// ---- the stream's MP3 frames (from the movie's 'A' packets), for the decoder
static uint8_t ring[SND_RING];
static uint32_t r_head, r_tail;         // (counts: their difference is what is there)
static bool r_end, is_stream;

size_t snd_room(void) { return is_stream ? SND_RING - (r_head - r_tail) : 0; }
void snd_feed(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n && r_head - r_tail < SND_RING; i++) ring[r_head++ % SND_RING] = p[i];
}
void snd_feed_end(void) { r_end = true; }
size_t pva_net_read(uint8_t *dst, size_t n)
{
    size_t k = 0;
    while (k < n && r_tail != r_head) dst[k++] = ring[r_tail++ % SND_RING];
    return k;
}
bool pva_net_ended(void) { return r_end && r_tail == r_head; }
static uint32_t end_at, hold_until;

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

bool snd_init(void)
{
    ok = pva_dec_init() && pva_hal_audio_init();
    if (ok) pva_dec_set_volume(80);
    return ok;
}

bool snd_open(const char *path, uint32_t *total_s)
{
    snd_close();
    if (!ok) return false;
    pva_track_info_t info;
    if (pva_dec_open(path, &info) != PVA_OK) return false;
    if (total_s) *total_s = info.total_seconds;
    offset_ms = 0;
    base_ms = 0;
    is_stream = false;
    audio_hal_mark_start();
    pva_hal_audio_mute(false);
    playing = true;
    ended = false;
    paused = false;
    hold_until = 0;
    return true;
}

bool snd_open_stream(uint32_t base, bool aac)
{
    snd_close();
    if (!ok) return false;
    r_head = r_tail = 0;
    r_end = false;
    pva_track_info_t info;
    if ((aac ? pva_dec_open_stream_aac(&info) : pva_dec_open_stream(&info)) != PVA_OK) return false;
    is_stream = true;
    offset_ms = 0;
    base_ms = (int32_t)base;
    audio_hal_mark_start();
    pva_hal_audio_mute(false);
    playing = true;
    ended = false;
    paused = false;
    hold_until = 0;
    return true;
}

void snd_close(void)
{
    if (!ok) return;
    if (playing || ended) pva_dec_close();
    pva_hal_audio_mute(true);
    playing = ended = paused = false;
    hold_until = 0;
    is_stream = false;
    base_ms = 0;
}

void snd_pump(void)
{
    if (!playing || paused) return;
    if (hold_until)
    {
        if ((int32_t)(now_ms() - hold_until) < 0) return;
        hold_until = 0;
        pva_hal_audio_mute(false);
    }
    for (int i = 0; i < 3; i++)
    {
        int r = pva_dec_step();
        if (r < 0)
        {
            playing = false;
            ended = true;
            end_at = now_ms() + 200;            // let the queued sound play out
            return;
        }
        if (r == 0) return;
    }
}

static int32_t inner_ms(void)
{
    if (paused) return paused_at;
    if (hold_until) return offset_ms;
    if (ended) return (int32_t)(now_ms() - end_at) >= 0 ? -1 : (int32_t)pva_dec_elapsed_ms();
    if (!playing) return -1;
    uint32_t t0 = audio_hal_first_commit_ms();
    if (!t0) return offset_ms;
    int32_t t = (int32_t)(now_ms() - t0);
    int32_t decoded = (int32_t)pva_dec_elapsed_ms() - offset_ms;
    if (t > decoded) t = decoded;
    return offset_ms + t;
}

int32_t snd_ms(void)
{
    int32_t t = inner_ms();
    return t < 0 ? t : base_ms + t;
}

void snd_pause(bool on)
{
    if (!playing || on == paused) return;
    if (on)
    {
        paused_at = inner_ms();
        paused = true;
        pva_hal_audio_mute(true);               // what is queued plays out silently
    }
    else
    {
        paused = false;
        offset_ms = (int32_t)pva_dec_elapsed_ms();
        audio_hal_mark_start();
        pva_hal_audio_mute(false);
    }
}

void snd_seek(uint32_t ms)
{
    if (!playing || is_stream) return;          // (a stream: opened again at the new time)
    paused = false;
    if (pva_dec_seek(ms / 1000u) == PVA_OK) offset_ms = (int32_t)(ms / 1000u * 1000u);
    else offset_ms = (int32_t)pva_dec_elapsed_ms();
    pva_hal_audio_mute(true);
    hold_until = now_ms() + 160;                // the I2S queue empties, then the new sound
    audio_hal_mark_start();
}

void snd_volume(int v)
{
    if (!ok) return;
    pva_dec_set_volume((uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v));
}

// The MP3 reader folds tag text to the font (PicoSing has the full table in
// game/song.c); PicoTube's titles come from the .PTV, so plain ASCII will do.
char song_fold_cp(uint32_t c)
{
    if (c == '\t') return ' ';
    if (c < 0x20 || c == 0x7F) return c ? '?' : 0;
    if (c < 0x7F || (c >= 0xA0 && c <= 0xFF)) return c == 0xAD ? 0 : (char)c;
    return '?';
}
