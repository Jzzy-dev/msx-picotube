// ptvwrite.h - writes a PicoTube movie (NAME.PTV) with the video encoder
// (vstream.c) and, from version 2, its sound. Shared by PicoAmp's converter
// and PicoTube's ptvenc.
//
// The file: "PTV1", then packets [type][length: 2][bytes]:
//   'M' (first) [version 2][screen][box w][box h][pictures a second x 100: 2]
//       [length ms: 4][key every ms: 2][flags: bit 0 sound inside]
//       [sound ahead ms: 2][title]           (version 1 ends at the key ms)
//   'F' 'P' 'I'  vstream's pictures, palettes, text (vstream.h)
//   'A' [ms: 4][MP3 frames]: the sound from ms on, about 100 ms a packet; it
//       comes "sound ahead" ms before the pictures of its time, so a player
//       reading the file in order has it in time
//   'K' [count: 2] count x [ms: 4][position: 4]: where to start reading to
//       show the key picture of ms (its sound first), at the end
//   'Z' [position of the 'K': 4]: the last packet (the file's last 7 bytes)
// A key picture (from black) every key ms.
#pragma once
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "vstream.h"

#define PTV_AHEAD_MS 600            // the sound ahead of its pictures
#define PTV_MAX_KEYS 4096

typedef struct
{
    FILE    *f;
    vstream *v;
    uint8_t *pk;
    size_t   cap;
    double   fps;
    unsigned key_ms, next_key;
    unsigned long pictures, bytes;
    // the sound (an MP3 without tags: ptvw_sound)
    FILE    *mp3;
    double   a_ms;                  // the time of the next MP3 frame
    uint32_t a_hist_ms[64], a_hist_pos[64];   // recent 'A' packets: where each starts
    int      a_hist;
    bool     a_end;
    uint32_t *k_ms, *k_pos;
    int      keys;
    // the data rate's limit (ptvw_limit): over it, the picture before is kept
    // (the next costs next to nothing): fewer new pictures, never more bytes
    double   max_bps, budget;
    uint8_t *held;
    size_t   held_n;
    unsigned long held_pics;        // pictures kept for the limit
    uint32_t a_mark;                // (the file's end after the last picture)
    long     n_at;                  // the note's average (ptvw_note; written at the end)
    uint32_t total;
} ptvw;

// screen 5 / 8, the box (128 x 106; SCREEN 5 large 192 x 144); sound: the
// movie has its sound inside (ptvw_sound before the first picture)
bool ptvw_open(ptvw *p, const char *path, int screen, int box_w, int box_h, double fps,
               uint32_t total_ms, unsigned key_ms, const char *title, int bright, int still, bool sound);
// the sound: an MP3 file (constant frames, no ID3 needed; tags are skipped)
bool ptvw_sound(ptvw *p, const char *mp3_path);
// the next picture, RGB w x h (vs_fit's size for the box)
bool ptvw_picture(ptvw *p, const uint8_t *rgb, int w, int h);
// at most kb_s KB a second, pictures and sound (0: no limit); e.g. 64 for the
// cartridge's WiFi (it gives about 70-80)
void ptvw_limit(ptvw *p, unsigned kb_s);
// the note (an 'N' packet right after 'M', before the sound): how it was made, for
// the players' lists: [1][the sound's kbit/s 2][the limit's KB/s 2 (0: none)]
// [KB a second on average 2 (written at the end)][the light, signed 1]. Readers
// that do not know 'N' skip it.
void ptvw_note(ptvw *p, unsigned snd_kbps, unsigned limit_kbs, int bright);
// where it came from (a 'U' packet after 'N': the link, e.g. YouTube's), for the lists
void ptvw_source(ptvw *p, const char *url);
unsigned ptvw_mp3_kbps(const char *mp3);    // an MP3's bit rate (its first frame), 0: not known

// a movie's header: its 'M' and (if there) its 'N' (f: open, at its start)
typedef struct
{
    uint32_t ms;
    int      screen, bw, bh;
    bool     note;                  // the rest from its note
    unsigned snd_kbps, limit_kbs, avg_kbs;
    int      bright;
    char     src[240];              // where it came from (its 'U': a link), "" if not said
} ptv_info;
bool ptvw_info(FILE *f, ptv_info *i);
bool ptvw_close(ptvw *p);           // the rest of the sound, the index; false: writing failed
// the modes as PicoAmp names them: "s8", "s5", "s5l"
bool ptvw_mode(const char *name, int *screen, int *box_w, int *box_h);
