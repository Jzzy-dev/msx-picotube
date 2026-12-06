// PicoTube - pcview.h - the PC's screen on the MSX (SCREEN 5 or 8): its frames
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "vstream.h"

void pcview_reset(void);        // a new start: everything goes out again, the pages unknown
// one frame into slot slot_no: the picture (if any) in a box of bw x bh, the
// five text lines (changed ones go out), a list for each VRAM page with only
// the picture's rows that differ from it, the palette (SCREEN 5). claims: the
// frames the MSX has taken so far; screen 5 or 8; mode: VM_PC or VM_PC8 (into
// the lists). Returns the most rectangles in a list.
int  pcview_frame(uint8_t *slot, int slot_no, const vs_dec *d, bool picture, const char *lines[5],
                  uint32_t claims, int screen, int bw, int bh, int mode);
// the player screen (SCREEN 8, ui.h): the picture in its box, the rest drawn
// from u; per page only what changed (by the widgets' states)
#include "ui.h"
int  pcview_player(uint8_t *slot, int slot_no, const vs_dec *d, bool picture, const ui_state *u,
                   uint32_t claims, int bw, int bh, int mode);
// the browser (SCREEN 7, ui.h): the rows that changed on each page (by their
// hashes), and one more each frame again (a byte lost on the way heals)
int  pcview_browser(uint8_t *slot, int slot_no, br_row_fn row_of, uint32_t claims, int mode);
bool pcview_dbg_browser_row(int slot_no, int page, int y, uint8_t *row);   // (the simulator: 256 bytes)
// a whole SCREEN 8 screen from its rows (row(y, 256 bytes)): per page only the rows that
// changed (by their hashes), and one more each frame again. Its memory (rows: the hashes)
// lies in the scratch below; the covers (covers.c)
#define PV_ROWS 212
typedef struct
{
    uint32_t slot_h[3][2][PV_ROWS];         // (PT_SLOTS) what each slot's lists make of each page
    uint32_t page_h[2][PV_ROWS];            // what each page shows
    bool     page_ok[2], slot_on[3];
    uint8_t  next[2];
} pv_rows_t;
typedef void (*pv_row_fn)(int y, uint8_t *o);
int  pcview_rows8(uint8_t *slot, int slot_no, pv_row_fn row, uint8_t bg, pv_rows_t *rs, uint32_t claims, int mode);   // bg: its background
// the player's picture copies' memory, for another screen meanwhile (the covers): the
// player's pictures go out whole again afterwards. NULL: back to the player's
uint8_t *pcview_scratch(size_t *n);
void pcview_scratch_end(void);
// row r (0-7) of a text at x into a SCREEN 8 row: 6- or 8-pixel characters (the MSX's font)
void pcview_text(uint8_t *o, int x, int r, const char *s, uint8_t fg, int cell);

// the MSX took slot slot_no (its data) for VRAM page page: that page shows it now
void pcview_take(const uint8_t *slot_data, int slot_no, int page);
unsigned pcview_copied_pct(void);       // of the picture's bytes, how many the MSX copied lately
// (the tests) the picture in a slot: place (x in bytes), bytes a row, rows, screen
bool pcview_slot_pic(int slot_no, int *x, int *y, int *wb, int *h, int *screen);
const char *pcview_dbg_text(int slot_no, int line);
unsigned pcview_dbg_line_at(int slot_no);
void pcview_dbg_pic(int slot_no, const uint8_t *slot, uint8_t *o);   // (the simulator: the picture out of the slot)
bool pcview_dbg_player_row(int slot_no, int page, int y, uint8_t *row);
