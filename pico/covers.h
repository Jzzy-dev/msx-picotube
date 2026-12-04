// PicoTube - covers.h - YouTube videos as covers: 3 x 3 a page in SCREEN 8,
// YouTube's thumbnails (the PC makes them: /movies/yt/thumbs) with a part of
// the title under each. Opened from a list with YouTube videos (C).
#pragma once
#include <stdint.h>
#include <stdbool.h>

// video i (0..n-1): its YouTube id, its name, a favourite; false: none
typedef bool (*cov_item_fn)(int i, const char **id, const char **name, bool *fav, uint32_t *ms);   // ms: its length, 0 not known

enum { COV_NONE, COV_PLAY, COV_FAV, COV_KEEP, COV_CLOSE };

bool cov_open(int n, int at, cov_item_fn item);     // false: no memory for it
void cov_close(void);
bool cov_on(void);
int  cov_sel(void);                 // the chosen video
int  cov_key(int k);                // COV_xxx: what the key asks of the caller (for cov_sel())
int  cov_click(int x, int y);       // the mouse (SCREEN 8 pixels): a cover chosen; on the chosen one: COV_PLAY
void cov_poll(void);                // often: the covers from the PC
bool cov_changed(void);             // something to draw again
void cov_refresh(void);             // the favourites' marks again
void cov_word(const char *w);       // a word at the bottom (until the next key)
int  cov_frame(uint8_t *slot, int slot_no, uint32_t claims, int mode);   // (SCREEN 8: mode VM_PC8)
