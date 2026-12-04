// PicoTube - plist.h - playlists on the card: M3U files (0:/PICOTUBE/LISTS/NAME.M3U,
// or any .M3U / .M3U8 on the card), and the queue (0:/PICOTUBE/QUEUE.M3U: up next,
// each taken out as it starts). An entry is a hist_t (history.h): 'm' a card movie,
// 'p' the PC's movie folder, 'u' a server's address, 'y' YouTube (its id).
//
// What PicoTube writes: #EXTM3U, then #EXTINF:SECONDS,TITLE and the address a line:
// the card "/MOVIES/X.PTV" ("1:/..." another partition), the PC "pc:FOLDER/X.PTV",
// a server "http://...", YouTube "https://www.youtube.com/watch?v=ID". What it reads
// besides: paths relative to the list's folder, '\' for '/', youtu.be links and
// such; what it cannot play (a PC's C:\..., not a .PTV) is skipped.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "history.h"

#define PL_DIR    "0:/PICOTUBE/LISTS"
#define PL_QUEUE  "0:/PICOTUBE/QUEUE.M3U"
#define PL_MAX    200                   // entries in a list (the queue too)

int  pl_list(const char *path, int from, int count, hist_fn fn, void *u);   // entries from..; returns how many in all
bool pl_get(const char *path, int i, hist_t *h);
bool pl_add(const char *path, const hist_t *h);     // at its end (the file made when it is not there)
bool pl_remove(const char *path, int i);
bool pl_move(const char *path, int i, int dir);     // one up (-1) or down (1)
bool pl_pop(const char *path, hist_t *h);           // the first, taken out (the queue)
bool pl_copy(const char *from, const char *to);
bool pl_delete(const char *path);
bool pl_create(const char *path);              // an empty one (#EXTM3U)
// PL_DIR's lists: fn(its name, its path) each; returns how many
int  pl_lists(void (*fn)(const char *name, const char *path, void *u), void *u);
// a name (the MSX's typing) as a path in PL_DIR; false: no name left
bool pl_path(const char *name, char *path, size_t n);
const char *pl_name(const char *path, char *o, size_t n);   // its name: the file's, without .M3U
bool pl_skipped(void);                  // the last pl_list met lines it cannot play
