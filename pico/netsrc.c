// PicoTube - netsrc.c - a movie over the network (see netsrc.h)
//
// One request at a time on its own web slot: GET with Range, the body into a
// ring; when the ring is nearly full the request holds (no more is asked of the
// ESP until there is room). A new place (a seek) ends the request and asks
// again from there once the old one has closed.
#include <stdio.h>
#include <string.h>
#include "netsrc.h"
#include "net/link.h"
#include "net/web.h"

static web_t w;
static bool w_ok, w_tried;
static uint8_t ring[NS_RING];
static uint32_t head, tail, pos;        // head - tail: there; pos: the file's byte at tail
static bool done, failed, pending, first, tail_req;
static uint32_t from_req, skip_left;
static uint32_t size;
static char url[320], hdr[64];
static char err[32];

#define HOLD_BELOW (link_usb() ? 8704u : 2048u)    // (the ESP answers 1 KB at a time, USB 4 KB)
#define GO_ABOVE   (link_usb() ? 12800u : 6144u)

bool ns_init(void)
{
    if (!w_tried) { w_tried = true; w_ok = web_init(&w); }
    return w_ok;
}

static bool body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    if (pending) return true;               // (the old request's last bytes: not ours)
    if (first)
    {
        first = false;
        // a server that sends it all (200, no Range): what is before the place is left out
        if (w.http == 200 && tail_req) { failed = true; snprintf(err, sizeof err, "THE SERVER CANNOT SEEK"); return true; }
        skip_left = w.http == 200 ? from_req : 0;
        size = w.range_total ? w.range_total : w.http == 200 ? w.content_len : 0;
    }
    if (skip_left) { size_t k = n < skip_left ? n : skip_left; p += k; n -= k; skip_left -= (uint32_t)k; }
    for (size_t i = 0; i < n; i++)
    {
        if (head - tail >= NS_RING) { failed = true; return true; }     // (cannot happen: it holds)
        ring[head++ % NS_RING] = p[i];
    }
    if (NS_RING - (head - tail) < HOLD_BELOW) w.hold = true;
    return false;
}

static void finished(web_t *ww, bool ok)
{
    (void)ww;
    if (pending) return;                    // (the old request ended: the new one starts)
    done = true;
    if (!ok) { failed = true; snprintf(err, sizeof err, "%s", web_error_text(&w)); }
}

static bool start(void)
{
    done = failed = false;
    err[0] = 0;
    pending = false;
    first = true;
    if (!web_start_x(&w, url, NULL, 0, NULL, hdr, body, finished, true))
    { failed = done = true; snprintf(err, sizeof err, "THE WIFI IS BUSY"); return false; }
    return true;
}

static bool go(const char *u, const char *h, uint32_t from, bool tail_)
{
    from_req = from;
    tail_req = tail_;
    if (!ns_init()) { failed = done = true; snprintf(err, sizeof err, "NO WIFI"); return false; }
    snprintf(url, sizeof url, "%s", u);
    snprintf(hdr, sizeof hdr, "%s", h);
    head = tail = 0;
    pos = from;
    size = 0;
    done = failed = false;
    if (web_busy(&w)) { web_abort(&w); pending = true; return true; }   // (once it has closed)
    return start();
}

bool ns_open(const char *u, uint32_t from)
{
    char h[64];
    snprintf(h, sizeof h, "Range: bytes=%lu-\r\n", (unsigned long)from);
    return go(u, h, from, false);
}

bool ns_open_tail(const char *u, uint32_t n)
{
    char h[64];
    snprintf(h, sizeof h, "Range: bytes=-%lu\r\n", (unsigned long)n);
    return go(u, h, 0, true);
}

void ns_close(void)
{
    pending = false;
    if (w_ok && web_busy(&w)) web_abort(&w);
    head = tail = 0;
    done = true;
}

void ns_poll(void)
{
    if (!w_ok) return;
    if (w.hold && NS_RING - (head - tail) >= GO_ABOVE) w.hold = false;
    web_poll(&w);
    if (pending && !web_busy(&w)) start();
}

size_t ns_avail(void) { return head - tail; }

bool ns_peek(uint8_t *p, size_t n)
{
    if (head - tail < n) return false;
    for (size_t i = 0; i < n; i++) p[i] = ring[(tail + i) % NS_RING];
    return true;
}

size_t ns_read(uint8_t *p, size_t n)
{
    size_t k = 0;
    while (k < n && tail != head) p[k++] = ring[tail++ % NS_RING];
    pos += (uint32_t)k;
    return k;
}

void ns_skip(size_t n)
{
    if (n > head - tail) n = head - tail;
    tail += (uint32_t)n;
    pos += (uint32_t)n;
}

uint32_t ns_tell(void) { return pos; }
bool ns_done(void) { return done && !pending; }
bool ns_failed(void) { return failed; }
bool ns_busy(void) { return pending || (w_ok && web_busy(&w)); }
uint32_t ns_size(void) { return size; }
const char *ns_error(void) { return err[0] ? err : "THE LINK WAS LOST"; }
