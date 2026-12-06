// PicoTube - netsrc.h - a movie over the network: an HTTP file read as a
// stream from any place (Range), through a ring (see netsrc.c)
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define NS_RING 32768u                  // (a whole big picture's packet fits)

bool     ns_init(void);
bool     ns_open(const char *url, uint32_t from);   // from: a byte (Range: bytes=from-)
bool     ns_open_tail(const char *url, uint32_t n); // the last n bytes (Range: bytes=-n)
void     ns_close(void);
void     ns_poll(void);
size_t   ns_avail(void);                // bytes there to read
bool     ns_peek(uint8_t *p, size_t n); // without taking them (false: not yet there)
size_t   ns_read(uint8_t *p, size_t n);
void     ns_skip(size_t n);
uint32_t ns_tell(void);                 // the file's byte the next read gives
bool     ns_done(void);                 // the request ended (all of it, or failed)
bool     ns_failed(void);
bool     ns_busy(void);                 // a request (or its end) still runs
uint32_t ns_size(void);                 // the file's size (from the server; 0: not said)
const char *ns_error(void);
