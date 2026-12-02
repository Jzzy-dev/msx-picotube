// PicoTube - ui.h - the player screen (SCREEN 8, after PicoAmp): what it
// shows, as movie.c fills it in; pcview_player draws it (pcview.c)
//
//   y   0-9    the title bar: PICOTUBE, PLAYING 2/5 (blue)
//   y  12-27   the time, big (red; counting down: with a -), beside it the
//              movie's name (yellow, scrolling when it is longer) and a line
//              of what it is (green)
//   y  30-35   the seek bar
//   y  38-143  the picture (the 128 x 106 box)
//   y 146-197  the spectrum (24 bars, 60 Hz - 16 kHz) or the scope, the VU
//              meters L and R
//   y 202-211  the controls, SHF, REP, EQ, VOL (as PicoAmp's bottom row)
// Dark: only the picture and (if on) the spectrum / scope, on black.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define UI_BANDS 24
#define UI_WAVE  64
#define UI_TITLE 25                 // characters of the name that show at a time
#define UI_BOX_Y 47

enum { UI_PLAY, UI_PAUSE, UI_STOP };
enum { UI_SPECTRUM, UI_SCOPE, UI_VIZ_OFF };

typedef struct
{
    uint8_t bg;                     // the background (SCREEN 8 colour)
    bool    dark;
    uint8_t viz;                    // UI_SPECTRUM, UI_SCOPE, UI_VIZ_OFF
    char    top[24];                // "PLAYING 2/5"
    char    time[8];                // "01:23", "-02:13", "1:02:03"
    char    title[UI_TITLE + 1];    // the part of the name that shows now
    char    info[UI_TITLE + 1];     // "S8 128X70 SD 25/25"
    uint8_t knob;                   // the seek bar: 0..236, 255: none
    uint8_t lv[UI_BANDS], peak[UI_BANDS], vu[2];      // 0..31
    int8_t  scope[UI_WAVE];
    uint8_t state;                  // UI_PLAY / UI_PAUSE / UI_STOP
    bool    shf, rep, mute;
    uint8_t vol;                    // 0..8 blocks
    char    eq[8];                  // "FLAT", "ROCK" ...
} ui_state;

// ---- the browser (SCREEN 7, 512 x 212, 16 colours: PicoAmp's palette),
// drawn by the cartridge: 26 rows of 85 characters (6 pixels), each with a
// colour a character and a background (pcview_browser)
#define BR_COLS 85
#define BR_ROWS 26
// PicoAmp's colours (its palette's indices)
enum { P_BLK = 1, P_BLUE_D, P_BLUE, P_CYAN, P_WHITE, P_GREY, P_GREEN_D, P_GREEN, P_YELLOW, P_ORANGE, P_RED,
       P_MAGENTA, P_GREY_D, P_NAVY, P_GREY_L };
typedef struct { char t[BR_COLS + 1]; uint8_t fg[BR_COLS], bk[BR_COLS]; uint8_t bg; } br_row;   // bk: a cell's own background (0: the row's)
typedef void (*br_row_fn)(int y, br_row *r);     // the browser's row y
