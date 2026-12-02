// PicoTube - net/link.h - the ESP's bytes: the UART (WiFi) or USB (link.c)
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// the platform: the ESP's UART ...
bool   uart_hal_open(void);
void   uart_hal_close(void);
size_t uart_hal_write(const uint8_t *p, size_t n);
size_t uart_hal_read(uint8_t *p, size_t n);
// ... and the USB serial port (CDC)
void   cdc_hal_poll(void);
bool   cdc_hal_connected(void);                      // the PC opened it (DTR)
size_t cdc_hal_write(const uint8_t *p, size_t n);
size_t cdc_hal_read(uint8_t *p, size_t n);

void link_poll(uint32_t now);                       // (often: app_poll)
bool link_usb(void);                                // PicoAmp over USB is the ESP now
extern uint32_t link_switches;
bool link_owns(void);                               // the PC's question about the card is on the wire
extern size_t (*link_card_answer)(const char *q, char *out, size_t cap);   // (movie.c)
