// PicoTube - app.h - core 1's work
#pragma once
#include <stdint.h>

void app_init(void);
#include <stdbool.h>
#include <stdint.h>
void app_poll(uint32_t now_ms);
bool app_idle(void);                // nothing plays or loads: core 1 may rest     // as often as possible
