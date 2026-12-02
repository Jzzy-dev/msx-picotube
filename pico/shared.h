// PicoTube - shared.h - what the PC's stream (pclink.c) and the movies
// (movie.c) both need, never at the same time: the decoded picture and a
// packet's bytes (28 KB once instead of twice)
#pragma once
#include <stdint.h>
#include "vstream.h"

#define SHARE_PKT_MAX (VS_MAX_BYTES + VS_MAX_BYTES / 64 + 256)     // the largest packet (a whole picture)
extern vs_dec  share_dec;
extern uint8_t share_pk[SHARE_PKT_MAX];
