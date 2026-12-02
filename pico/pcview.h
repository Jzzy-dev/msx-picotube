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
// the MSX took slot slot_no (its data) for VRAM page page: that page shows it now
void pcview_take(const uint8_t *slot_data, int slot_no, int page);
unsigned pcview_copied_pct(void);       // of the picture's bytes, how many the MSX copied lately
// (the tests) the picture in a slot: place (x in bytes), bytes a row, rows, screen
bool pcview_slot_pic(int slot_no, int *x, int *y, int *wb, int *h, int *screen);
const char *pcview_dbg_text(int slot_no, int line);
bool pcview_dbg_player_row(int slot_no, int page, int y, uint8_t *row);
