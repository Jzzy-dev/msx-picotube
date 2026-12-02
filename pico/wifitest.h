// PicoTube - wifitest.h - the WiFi to the PC: its answers' time and its speed
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define WT_SECS   20                // seconds of downloading
typedef struct
{
    bool     running, done;
    char     err[40];
    int      pings;                 // answers so far (of WT_PINGS)
    uint32_t ping_best, ping_sum;   // ms
    uint32_t bytes, first_at, last_at;
    uint16_t sec[WT_SECS];          // KB/s each second
    int      secs;
    uint16_t now_kbs, low, high;
} wt_state_t;
#define WT_PINGS  5

void wt_start(void);
void wt_stop(void);
void wt_poll(uint32_t now);
const wt_state_t *wt_state(void);
uint32_t wt_avg_kbs(void);          // 0: not known
