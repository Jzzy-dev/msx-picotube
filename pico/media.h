// PicoTube - media.h - movies on PicoAmp for Windows and on media servers
// (UPnP / DLNA) in the network, as folders (media.c)
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { MEDIA_IDLE, MEDIA_BUSY, MEDIA_DONE, MEDIA_FAILED };

// an entry of a folder: kind 'd' a folder (ref: its id / name), 'n' a movie
// (ref: its address, or for PicoAmp \x01 and the way to it); false: the list is full
typedef bool (*media_add_fn)(const char *name, const char *ref, char kind, uint32_t size, uint32_t ms);
// how the movie just added was made (PicoAmp's "i" line: its note), if it says
extern void (*media_made)(int screen, int bw, int bh, unsigned snd_kbps, unsigned limit_kbs, unsigned avg_kbs);

#include "net/web.h"
web_t *media_web(void);                     // the web client (fetch.c uses it too, never at the same time)
// a movie's address from its entry (PicoAmp's: made from the way to it)
void media_movie_url(const char *ref, char *out, size_t n);
bool media_search(const char *pc);          // the sources: pc "ip:port" (PicoAmp), then the servers found
int  media_count(void);
const char *media_name(int i);
bool media_is_pc(int i);
bool media_open(int i, media_add_fn add);   // a source's top folder
bool media_enter(const char *ref, media_add_fn add);
bool media_up(media_add_fn add);            // false at a source's top
bool media_at_top(void);
// PicoAmp's folders (PicoTube 1.14 on, PicoAmp 1.14 on): a page of them, in an order
// ('n' name, 'd' date added, 's' size, 'l' length, 'v' the screen); set before open /
// enter / up / again. media_more: the PC has more after this page
bool media_in_pc(void);                     // the source now is PicoAmp
void media_page(uint16_t from, uint8_t n, char sort);
bool media_more(void);
bool media_again(media_add_fn add);         // the folder now, again (another page, order)
extern void (*media_dated)(uint32_t yyyymmdd);  // the movie just added: the day it came
void media_cancel(void);
void media_poll(void);
int  media_state(void);                     // MEDIA_*
const char *media_error(void);
