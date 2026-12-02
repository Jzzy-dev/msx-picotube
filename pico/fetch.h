// PicoTube - fetch.h - movies from PicoAmp's outbox to the card (fetch.c)
#pragma once
#include <stdint.h>
#include <stdbool.h>
// asks the PC; after it (or at once when it cannot ask: false) after() lists the card
bool fetch_start(void (*after)(void));
bool fetch_busy(void);
void fetch_stop(void);               // ESC: a .part stays for next time
void fetch_poll(uint32_t now);
