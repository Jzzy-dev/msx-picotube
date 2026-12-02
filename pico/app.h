// PicoTube - app.h - core 1's work
#pragma once
#include <stdint.h>

void app_init(void);
void app_poll(uint32_t now_ms);     // as often as possible
