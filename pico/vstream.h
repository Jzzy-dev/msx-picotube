// vstream.h - the PC's screen for PicoTube on the MSX (the PicoVerse 2350):
// pictures made into SCREEN 5 ones (16 of the MSX's 512 colours, ordered
// dithering) or SCREEN 8 ones (its 256 fixed colours, dithered), sent as the
// bytes that changed.
//
// The stream (the body of GET /video, after the 4 bytes "PTV1"): packets
//   [type] [length lo] [length hi] [payload]
//   'P'  the palette: 16 x 2 bytes as the VDP takes them (0RRR0BBB, 00000GGG);
//        0 is black and 15 white (for PicoTube's text). SCREEN 5 only.
//   'F'  a picture: [flags] [width] [height] [time ms, 4 bytes LE]
//        flags: bit 0 from black, bit 1 SCREEN 8 (a byte a pixel, GGGRRRBB;
//        else two pixels a byte, the left one in the high nibble)
//        then the bytes (rows one after the other) against the last picture:
//          00-7F  the next n+1 bytes stay
//          80-BF  n-7Fh bytes follow (1-64)
//          C0-FF  the next byte, n-BEh times (2-65)
//   'I'  the lines under the picture: text, rows split by \n
//   'T'  the PC's time for the picture: [taking the screen, ms, 2 bytes LE]
//        [making the picture, ms, 2 bytes LE] [how: 'D' Desktop Duplication,
//        'G' GDI, 'T' a test picture]
// A new screen, width or height, or the first picture, comes from black.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// (bigger pictures: SCREEN 8 up to 172 x 140, SCREEN 5 up to 252 x 192)
#define VS_MAX_W     252
#define VS_MAX_H     192
#define VS_MAX_BYTES 24192       // 252 x 192 / 2; SCREEN 8 172 x 140 = 24080

typedef struct vstream vstream;

vstream *vs_new(void);
void     vs_free(vstream *v);
// screen 5 or 8; brightness -2 .. +3 (0: as the picture is, after the
// automatic contrast)
void     vs_options(vstream *v, int screen, int bright);
// 0-3: how much a pixel may change before it gets a new colour (0: always
// the nearest; 1 small changes stay; 3 most stay, but motion smears)
void     vs_still(vstream *v, int still);
// the picture's size on the MSX for a source of sw x sh in a box of bw x bh
// (SCREEN 5: 128 x 106 or 192 x 144; SCREEN 8: 128 x 106); widths a multiple of 4
void     vs_fit(int sw, int sh, int bw, int bh, int *w, int *h);
// one picture (RGB, 3 bytes a pixel, w x h as vs_fit gave): the packets for
// it go to out (at most cap bytes; it needs vs_max_packet()); their length
size_t   vs_encode(vstream *v, const uint8_t *rgb, int w, int h, uint32_t ms, uint8_t *out, size_t cap);
size_t   vs_max_packet(void);
size_t   vs_info(const char *text, uint8_t *out, size_t cap);
void     vs_force_key(vstream *v);     // the next picture from black

// The part of a source that moves (a video in a browser or a player): feed
// a small picture of the whole source now and then (at most 64 x 64; a new
// size starts over); vs_crop_get gives the part in thousandths of the source
// (x0, y0, x1, y1), or false: the whole (nothing clear yet).
typedef struct
{
    int aw, ah, feeds;
    uint8_t prev[64 * 64 * 3];
    uint16_t act[64 * 64];
    int box[4], cand[4], stable;       // in cells
    bool have;
} vs_crop;
void vs_crop_reset(vs_crop *c);
void vs_crop_feed(vs_crop *c, const uint8_t *rgb, int aw, int ah);
bool vs_crop_get(const vs_crop *c, int r[4]);

// the decoder (PicoTube does the same on the cartridge; for the tests)
typedef struct
{
    uint8_t fb[VS_MAX_BYTES];
    uint8_t pal[32];
    int w, h, screen;
    uint32_t ms, pictures;
    char info[128];
} vs_dec;
// one packet's payload; false: broken
bool vs_decode(vs_dec *d, uint8_t type, const uint8_t *p, size_t n);
