// PicoTube - render.h - the test picture, text, and a frame's rectangles
#pragma once
#include <stdint.h>
#include <stdbool.h>

void render_init(void);
// One frame of a test mode (proto.h VM_S5_FULL ... VM_S8_FULL) into a slot:
// the picture, its rectangle and (SCREEN 5) palette. fps10: the rate the MSX
// shows, in tenths.
void render_frame(uint8_t *slot, int mode, uint32_t t_ms, uint32_t frame, unsigned fps10);

// text in a SCREEN 5 picture of wb bytes a row; returns the x after it
int  render_text5(uint8_t *d, int wb, int x, int y, const char *s, int fg, int bg);
// a slot's rectangle list for a VRAM page (proto.h), and its entries
uint8_t *render_tab(uint8_t *slot, int page);
void render_copy(uint8_t *tab, int i, unsigned data_off, unsigned vaddr, int wb, int rows, int rb);
void render_fill(uint8_t *tab, int i, uint8_t colour, int x, int y, int w, int h);
void render_table(uint8_t *tab, int count, bool pal, int mode);   // mode: bits 7-4
