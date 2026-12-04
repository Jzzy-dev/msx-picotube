// PicoTube - yt.h - YouTube through PicoAmp for Windows (yt.c): a search, a
// movie made on the PC and played while it is made
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "history.h"

enum { YT_IDLE, YT_BUSY, YT_DONE, YT_FAILED };
typedef void (*yt_add_fn)(const char *title, const char *id, uint32_t ms);
typedef void (*yt_list_fn)(const char *name, uint32_t ms);

typedef struct
{
    char     phase[12];             // idle fetch sound pictures done failed
    int      pct;
    bool     ready;                 // it can start playing now
    uint32_t ms;                    // its length
    char     name[64], msg[80];
} yt_status_t;

bool yt_busy(void);                         // a question to the PC under way
bool yt_search(const char *q, int page, yt_add_fn add);   // "" : the link on the PC's clipboard; 15 a page
int  yt_found(void);                            // videos the last search gave
bool yt_get(const char *id, const char *opts);  // make it ("&r=64&m=s8&b=0&k=96"; then yt_ask_status)
bool yt_delete(const char *rel);                // a movie in the PC's movie folder (its recycle bin)
// previews (get with "&p=1"): made in the PC's History (its last 5); G keeps one
bool yt_keep(const char *id);                   // the one made last (by its id)
bool yt_keep_path(const char *rel);             // one of History ("History/NAME.PTV")
const char *yt_kept(void);
bool yt_preview(void);                          // get made it a preview (else PicoAmp for Windows is older)                      // after keep: its name now ("": kept when it is made)
bool yt_list(const char *rel, yt_list_fn fn);   // a folder of the PC's movies: its movies
// the PC's playlists (Videos\PicoTube\Playlists: .M3U), and one of them a line at a
// time ("" names: an older PicoAmp, none)
typedef void (*yt_pls_fn)(const char *name);
typedef void (*yt_pl_fn)(const hist_t *h);
bool yt_plists(yt_pls_fn fn);
bool yt_plist(const char *name, yt_pl_fn fn);
int  yt_skipped(void);                          // the playlist's lines not for PicoTube
bool yt_ask_status(void);
bool yt_stop(void);
void yt_poll(void);
int  yt_state(void);
const char *yt_error(void);
const yt_status_t *yt_status(void);
