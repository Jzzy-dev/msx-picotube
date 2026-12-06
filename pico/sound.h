// PicoTube - sound.h - a movie's sound (MP3 or WAV from the card), core 1
// The cartridge: sound_pico.c (PicoAmp's decoder and I2S output, from
// PicoSing). The simulator has its own.
#pragma once
#include <stdint.h>
#include <stdbool.h>

bool    snd_init(void);                         // once, on core 1; false: no sound output
bool    snd_open(const char *path, uint32_t *total_s);  // false: not there / not playable
void    snd_close(void);
void    snd_pump(void);                         // decode more when there is room (often)
int32_t snd_ms(void);                           // where the sound is (ms); -1: it ended
void    snd_pause(bool on);
void    snd_seek(uint32_t ms);                  // (to the second before)
void    snd_volume(int v);                      // 0-100

// The sound inside a movie (its 'A' packets): MP3 frames (or AAC's ADTS frames:
// aac) fed as the file is read, from the time base_ms on. snd_ms, snd_pause,
// snd_close as above; a seek opens it again at the new time.
#define SND_RING 12288u
bool    snd_open_stream(uint32_t base_ms, bool aac);
size_t  snd_room(void);                         // bytes snd_feed takes now
void    snd_feed(const uint8_t *p, size_t n);
void    snd_feed_end(void);                     // no more: what is there plays out
