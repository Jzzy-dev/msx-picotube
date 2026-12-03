// PicoTube - yt.h - YouTube through PicoAmp for Windows (yt.c): a search, a
// movie made on the PC and played while it is made
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { YT_IDLE, YT_BUSY, YT_DONE, YT_FAILED };
typedef void (*yt_add_fn)(const char *title, const char *id, uint32_t ms);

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
bool yt_ask_status(void);
bool yt_stop(void);
void yt_poll(void);
int  yt_state(void);
const char *yt_error(void);
const yt_status_t *yt_status(void);
