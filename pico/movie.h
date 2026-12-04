// PicoTube - movie.h - movies from the microSD card (core 1), see movie.c
#pragma once
#include <stdint.h>
#include <stdbool.h>

bool movie_playing(void);                   // a movie plays or starts now (app.c: core 1's rest)
bool movie_busy(void);                      // core 1 may not rest (app.c)
bool movie_active(void);                    // a movie is open
void movie_command(int c, uint8_t arg);     // CMD_LIST_SD, CMD_PLAY_SD, CMD_STOP
void movie_key(int k);                      // SPACE, left / right, up / down
void movie_click(int button, int x, int y, int mode);   // the mouse (x 0-255, y 0-211)
void movie_poll(uint32_t now);              // often: the sound, the pictures due
void movie_stop(void);
// a VM_PC / VM_PC8 frame into the slot when there is something new; false: nothing
bool movie_frame(uint8_t *slot, int slot_no, uint32_t now, bool force, int mode);
void movie_no_title(void);                  // no title film at the start (tests)
