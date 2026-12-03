// PicoTube - pclink.h - the PC's screen through PicoAmp for Windows (core 1)
#pragma once
#include <stdint.h>
#include <stdbool.h>

void pclink_init(void);
void pclink_poll(uint32_t now);         // often: the address typed, the WiFi
void pclink_command(int c, uint8_t a);  // CMD_LIST, CMD_WATCH, CMD_STOP
void pclink_key(int k);
const char *pclink_pc(void);            // the PC's address ("": none set)
bool pclink_net(void);                  // the WiFi is there
// a VM_PC / VM_PC8 frame into the slot when there is something new (a
// picture, or 250 ms went by); false: nothing to show
bool pclink_frame(uint8_t *slot, int slot_no, uint32_t now, bool force, int mode);

// from the platform
uint32_t plat_ms(void);
void plat_load_pc(char *out, int size);
void plat_save_pc(const char *pc);
void plat_to_picoamp(uint32_t delay_ms);       // PICOTUBE_DUAL: restart as PicoAmp
