// PicoTube - video for the MSX2 with a PicoVerse 2350
// proto.h - what the MSX sees of the cartridge (shared by firmware and tests)
//
// Cartridge addresses
//   4000h-7EFFh  the MSX ROM (msx/picotube.asm)
//   7F00h-7F7Fh  status (read, below)
//   7F80h-7F8Fh  write registers (below)
//   8000h-BFFFh  data window: one 16 KB bank of the Pico's memory, chosen by
//                writing its number to 7F84h
//
// Frames: three slots of four banks (64 KB) each, so the Pico can always
// draw the newest picture into a slot the MSX is not reading and that is
// not the one waiting to be taken. The MSX writes 7F85h ("take the newest
// frame") with the VRAM page it will write it to (0-2), and then reads which
// slot it got, and its sequence number, from the status. It keeps that slot
// until it takes the next one, and writes 7F8Bh when it has copied it.
//
// A frame is a list of rectangles for each page (only the rows of the picture
// that differ from what that page shows), in the slot's bank 3: page p's list
// at BC00h + p * 128:
//   +0 count (1-15), +1 flags (bit 0: set the palette; bits 7-4: the mode),
//   +2 the rectangles:
//   copy  [1 + data bits 7-2] [data / 256] [VRAM address on page 0: A0-7, A8-15, A16]
//         [bytes a row, 0 = 256] [rows] [bytes a VRAM line / 128, bit 7: full
//         lines, one block]
//   fill  [2] [colour byte] [x / 2] [y] [width / 2, 0 = 256 px] [height] [0] [0]
//         (SCREEN 5: HMMV on the page; the MSX waits for it before the next copy)
//   runs  [3 + data bits 7-2] [data / 256] [0 ...]: at the data, runs of bytes
//         for this page: [R#14 value] [8Eh] [A7-A0] [A13-A8 + 40h] (the VDP's
//         address, sent as they are to port 99h) [the MSX's entry into its
//         128 OUTIs for the length: C400h - 2 * length, lo, hi] [the bytes];
//         FFh: on at the start of the next bank; FEh: the end
// The data of a copy is in the slot from its offset (a multiple of 4); its
// rows never cross a bank. The SCREEN 5 palette is the slot's last 32 bytes (BFE0h).
// Bank 12: 16 KB of fixed test bytes (speed test). Bank 13: text (lists).
#pragma once
#include <stdint.h>
#include <stdbool.h>

// core 0 code runs from RAM on the Pico (no flash cache misses on the bus)
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define PT_RAMFUNC(f) __not_in_flash_func(f)
#else
#define PT_RAMFUNC(f) f
#endif

#define PT_VERSION      0x06

#define PT_BANK_SIZE    16384u
// (two slots, room for the bigger pictures; the MSX still selects banks 12 and 13
// for the test and the text, which are 8 and 9 in the memory)
#define PT_SLOTS        2u
#define PT_SLOT_BANKS   4u
#define PT_SLOT_SIZE    (PT_SLOT_BANKS * PT_BANK_SIZE)
#define PT_TAB_OFFSET   (PT_SLOT_SIZE - 1024u)    // page p's list at + p * PT_TAB_SIZE
#define PT_TAB_SIZE     128u
#define PT_TAB_MAX      15u
#define PT_PAL_OFFSET   (PT_SLOT_SIZE - 32u)
#define PT_TEST_BANK    12u
#define PT_TEXT_BANK    13u
#define PT_NBANKS       10u                         // (the memory's banks)
#define PT_TEST_MEM     8u
#define PT_TEXT_MEM     9u

#define R_COPY          1
#define R_FILL          2
#define R_RUNS          3
#define R_FULL          0x80
#define T_PAL           1

// ---- status (7F00h + offset) ----
#define ST_MAGIC0       0x00    // 'P'
#define ST_MAGIC1       0x01    // 'T'
#define ST_VERSION      0x02
#define ST_SLOTS        0x03
#define ST_SEQ          0x04    // + 1 each time a new frame is ready
#define ST_TESTSUM      0x06    // 16-bit sum of the test bank's bytes (lo, hi)
#define ST_MODE         0x08    // the mode being drawn
#define ST_TAKEN_SLOT   0x09    // after a write to 7F85h: the slot (FFh: none yet)
#define ST_TAKEN_SEQ    0x0A    //   and that frame's sequence number
#define ST_NET          0x0B    // the last command: 0 nothing, 1 busy, 2 done, 3 failed
#define ST_COUNT        0x0C    // the list's entries (W_CMD 1)
#define ST_PCSCREEN     0x0D    // watching the PC: the screen it should be in (5 or 8)
#define ST_MSGSEQ       0x0E    // + 1 each time ST_MSG has news while busy (progress)
#define ST_KIND         0x0F    // CMD_PLAY_SD done: KIND_LIST (a folder: the list again) or KIND_PLAY
#define KIND_LIST       1
#define KIND_PLAY       2
#define ST_CURSOR       0x10    // the browser's list: the entry to start on (the movie that plays)
#define ST_PLAYER       0x11    // 1: a movie is chosen (ESC in the browser goes back to it)
#define ST_PCADDR       0x40    // the PC's address, 0-terminated (32 bytes)
#define ST_MSG          0x60    // a message (why it failed), 0-terminated (32 bytes)

#define NET_IDLE        0
#define NET_BUSY        1
#define NET_DONE        2
#define NET_FAILED      3

// ---- write registers ----
#define W_KEY           0x7F80u // a key from the MSX
#define W_BANK          0x7F84u // the bank in 8000h-BFFFh
#define W_TAKE          0x7F85u // take the newest frame, for VRAM page (data) 0-2
#define W_MODE          0x7F86u // the video mode to draw (below), 0 = none
#define W_HELLO         0x7F87u // A5h: the ROM started
#define W_TEXT          0x7F88u // the PC's address, a character at a time, 0 = end
#define W_CMD           0x7F89u // a command (below)
#define W_ARG           0x7F8Au // its argument (write it first)
#define W_DONE          0x7F8Bu // the frame taken is in VRAM
#define W_CLICK         0x7F8Du // a mouse click: 1 left / 2 right, x (0-255), y (0-211); (0 first: in step)
#define PT_CLICK        0x1000000 // pt_key(): a click, button << 16 | x << 8 | y
#define W_FONT          0x7F8Cu // the MSX's font (its BIOS's), 2048 bytes one after the other after W_HELLO

#define CMD_LIST        1       // the PC's screens and windows -> text bank, ST_COUNT
#define CMD_WATCH       2       // show entry W_ARG of the list (mode VM_PC)
#define CMD_STOP        3       // stop showing it (or the movie)
#define CMD_LIST_SD     4       // the movies on the microSD card -> text bank, ST_COUNT
#define CMD_UP          6       // the browser: the folder above (BS)
#define CMD_RELIST      7       // the browser: the list again for W_ARG columns (40, 80)
#define CMD_PLAYER      8       // the player's screen (the start; mode VM_PC8), a movie or not
#define CMD_BYE         9       // PICOTUBE_DUAL: the MSX waits in its RAM now: restart as PicoAmp
#define CMD_PLAY_SD     5       // open entry W_ARG of that list: a movie plays (mode VM_PC; ST_PCSCREEN), a folder lists (ST_KIND)

// ---- video modes ----
#define VM_NONE         0
#define VM_S5_FULL      1       // test: SCREEN 5, 256 x 212, 16 colours
#define VM_S5_WIN       2       // test: SCREEN 5, 128 x 106 in the middle
#define VM_S8_WIN       3       // test: SCREEN 8, 128 x 106, 256 colours
#define VM_S8_FULL      4       // test: SCREEN 8, 256 x 212
#define VM_PC           5       // the PC's screen (SCREEN 5)
#define VM_PC8          6       // the PC's screen (SCREEN 8)
#define VM_BROWSE       7       // the movies' browser (SCREEN 7, drawn by the cartridge)
#define VM_COUNT        8

extern uint8_t pt_buf[PT_NBANKS * PT_BANK_SIZE];
extern volatile uint8_t pt_status[128];
#define PT_ROM_SIZE 8192u           // the MSX program (msx/picotube.asm asserts it fits), seen twice in 4000h-7EFFh
extern uint8_t pt_rom[PT_ROM_SIZE];
extern volatile uint32_t pt_bank_base;
extern uint8_t pt_font[2048];                    // the MSX's font (W_FONT): 8 bytes a character, bit 7 left
extern volatile uint16_t pt_font_n;              //   its bytes so far (2048: all there)

// The MSX reads a byte (4000h-BFFFh; the caller checks the range)
static inline uint8_t pt_read(uint16_t addr)
{
    if (addr >= 0x8000u) return pt_buf[pt_bank_base + (addr & 0x3FFFu)];
    if ((addr & 0xFF80u) == 0x7F00u) return pt_status[addr & 0x7Fu];
    return pt_rom[addr & (PT_ROM_SIZE - 1u)];
}

void pt_init(const uint8_t *rom);
void pt_write(uint16_t addr, uint8_t data);      // core 0: the MSX wrote
int  pt_key(void);                               // next key from the MSX (or PT_CLICK | ...), -1: none
int  pt_command(uint8_t *arg);                   // next command (CMD_*), 0: none
bool pt_text(char *out, int size);               // the address typed, once complete
int  pt_mode(void);                              // the mode the MSX asked for

// core 1: a slot to draw into (or -1: none free now), then publish it
int  pt_begin_frame(void);
// the takes since the last call: the slot and the page each went to (in order); false: none
bool pt_take(int *slot, int *page);
uint32_t pt_lost(void);                          // frames replaced before the MSX took them
uint32_t pt_copy_us(void);                       // the MSX's copies: their time, averaged (us)
void pt_publish(int slot);
// publish it only if the MSX took no frame since claims_before (the lists for
// the pages were made for what they showed then) and the mode is still mode
bool pt_publish_if(int slot, uint32_t claims_before, int mode);
uint8_t *pt_slot(int slot);
unsigned pt_fps10(uint32_t now_ms);              // frames the MSX took a second, x 10
uint32_t pt_claims(void);                        // frames the MSX has taken
void pt_mode_reset(int mode);                    // the mode changed: no frames out

void pt_status_str(int at, const char *s, int size);

// From the platform: a lock shared by both cores, microseconds
uint32_t pt_us(void);
uint32_t pt_lock(void);
void pt_unlock(uint32_t saved);
