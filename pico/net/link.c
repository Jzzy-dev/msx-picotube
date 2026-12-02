// PicoTube - net/link.c - the ESP's bytes over the UART (the ESP-01, WiFi) or over
// USB (a cable to the PC: PicoAmp for Windows answers as the ESP would, with the
// PC's own network)
//
// The USB serial port (CDC): when the PC opens it (DTR), the cartridge says
// "PICOTUBE USB 1" every half second; PicoAmp answers "VESP 1" and from then on
// it is the ESP: the same requests and answers (esp.c), at USB's speed. When the
// PC closes the port, the UART again.
#include <string.h>
#include "net_int.h"
#include "link.h"

static bool usb_on, usb_heard;      // (heard: PicoAmp answered; it takes over between requests)
static uint32_t said_at;
static char heard[16];
static int heard_n;
uint32_t link_switches;

bool link_usb(void) { return usb_on; }

// ---------------------------------------------------------------- the PC asks about the card
// Over the cable only, between the ESP's requests (esp_quiet): the cartridge asks
// [0xC0][0][0] "anything?" every quarter second; PicoAmp answers [0xC0][0][len][a
// question] (or no question); the answer goes as [0xC1][len][...] and PicoAmp says
// [0xC1][0][0][0]. Meanwhile the wire is the link's (link_owns: esp.c waits).
// A PicoAmp before 1.9 answers [0xC0][1][0][0] (it does not know it): nothing asked.
#define FN_ASK  0xC0
#define FN_TELL 0xC1
#define ANS_MAX 1024
size_t (*link_card_answer)(const char *q, char *out, size_t cap);
static enum { C_IDLE, C_SEND, C_WAIT } cst;
static uint8_t c_fn;                        // the answer waited for
static uint32_t c_at, c_deadline;
static uint8_t c_out[3 + ANS_MAX];
static size_t c_n, c_sent;
static uint8_t c_hdr[4];
static int c_hn;
static uint16_t c_len, c_got;
static char c_q[256];

bool link_owns(void) { return cst != C_IDLE; }

static void c_send(uint8_t fn, const uint8_t *p, size_t n, uint32_t now)
{
    c_out[0] = fn;
    c_out[1] = (uint8_t)(n >> 8);
    c_out[2] = (uint8_t)n;
    if (n) memcpy(c_out + 3, p, n);
    c_n = 3 + n;
    c_sent = 0;
    c_fn = fn;
    c_hn = 0;
    c_got = 0;
    cst = C_SEND;
    c_deadline = now + 1500u;
}

static void card_poll(uint32_t now)
{
    if (cst == C_IDLE)
    {
        if (!link_card_answer || !esp_quiet() || now - c_at < 250u) return;
        c_at = now;
        c_send(FN_ASK, NULL, 0, now);
    }
    if ((int32_t)(now - c_deadline) >= 0) { cst = C_IDLE; return; }    // (no answer: the ESP's again)
    if (cst == C_SEND)
    {
        c_sent += cdc_hal_write(c_out + c_sent, c_n - c_sent);
        if (c_sent < c_n) return;
        cst = C_WAIT;
    }
    uint8_t b;
    while (cst == C_WAIT && cdc_hal_read(&b, 1) == 1)
    {
        if (c_hn < 4)
        {
            if (c_hn == 0 && b != c_fn) continue;                    // (stray: hunt)
            c_hdr[c_hn++] = b;
            if (c_hn < 4) continue;
            c_len = (uint16_t)(c_hdr[2] << 8 | c_hdr[3]);
            if (c_hdr[1] != 0) c_len = 0;
            if (c_len) continue;
        }
        else
        {
            if (c_got < sizeof c_q - 1) c_q[c_got] = (char)b;
            if (++c_got < c_len) continue;
        }
        // the whole answer
        if (c_fn == FN_ASK && c_len)
        {
            c_q[c_got < sizeof c_q - 1 ? c_got : sizeof c_q - 1] = 0;
            size_t n = link_card_answer(c_q, (char *)c_out + 3, ANS_MAX);
            c_send(FN_TELL, NULL, 0, now);
            c_out[1] = (uint8_t)(n >> 8);
            c_out[2] = (uint8_t)n;
            c_n = 3 + n;
            c_at = now;
            return;
        }
        if (c_fn == FN_TELL) c_at = now - 230u;          // (told: the next question soon)
        cst = C_IDLE;
    }
}

void link_poll(uint32_t now)
{
    cdc_hal_poll();
    if (!cdc_hal_connected())
    {
        if (usb_on) { usb_on = false; link_switches++; }
        cst = C_IDLE;
        usb_heard = false;
        heard_n = 0;
        return;
    }
    if (usb_on) { card_poll(now); return; }
    if (usb_heard)
    {
        // (not in the middle of a request: its answer comes from where it went)
        if (esp_quiet()) { usb_on = true; usb_heard = false; link_switches++; }
        return;
    }
    if (now - said_at >= 500u)
    {
        static const char hi[] = "PICOTUBE USB 1\r\n";
        cdc_hal_write((const uint8_t *)hi, sizeof hi - 1);
        said_at = now;
    }
    uint8_t c;
    while (!usb_heard && cdc_hal_read(&c, 1) == 1)
    {
        if (c == '\n' || c == '\r')
        {
            heard[heard_n] = 0;
            if (!strcmp(heard, "VESP 1")) usb_heard = true;
            heard_n = 0;
        }
        else if (heard_n < (int)sizeof heard - 1) heard[heard_n++] = (char)c;
    }
}

bool nethal_open(void) { return uart_hal_open(); }
void nethal_close(void) { uart_hal_close(); }
size_t nethal_write(const uint8_t *p, size_t n) { return usb_on ? (cst != C_IDLE ? 0 : cdc_hal_write(p, n)) : uart_hal_write(p, n); }
size_t nethal_read(uint8_t *p, size_t n)
{
    if (!usb_on) return uart_hal_read(p, n);
    cdc_hal_poll();
    if (cst != C_IDLE) return 0;                    // (the link's answer comes)
    return cdc_hal_read(p, n);
}
