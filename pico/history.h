// PicoTube - history.h - what was played, newest first, on the card
// (0:/PICOTUBE/HISTORY.TXT, at most HIST_MAX): the card's movies, the PC's, a
// server's, YouTube's (its id: played again as a preview, the PC keeps the last 5
// made). G marks one kept. The card must be mounted.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define HIST_MAX 50
#define FAVS_MAX 100

// two lists the same way: what was played (HISTORY.TXT), the favourites (FAVS.TXT)
enum { HIST_PLAYED, HIST_FAVS };
void hist_select(int which);                    // the list the calls below are about
typedef struct
{
    char     kind;                  // 'm' the card (ref: its path), 'p' the PC's movie folder (ref: its path
                                    // there), 'u' a server's (ref: its address), 'y' YouTube (ref: its id)
    bool     kept;                  // G: kept
    uint32_t ms;
    char     ref[168], name[64];
} hist_t;
typedef void (*hist_fn)(const hist_t *h, int i, void *u);

bool hist_note(char kind, const char *ref, const char *name, uint32_t ms);   // played now: on top
bool hist_has(char kind, const char *ref);      // in it?
bool hist_kept(char kind, const char *ref);     // G: marked kept (false: not in it)
bool hist_remove(char kind, const char *ref);   // its line (the movie itself stays)
bool hist_clear(void);                          // all of it
int  hist_list(int from, int count, hist_fn fn, void *u);   // lines from..from+count-1; returns how many in all
