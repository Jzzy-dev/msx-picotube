// PicoTube - wifitest.c - the WiFi to the PC (see wifitest.h)
//
// Five small requests to PicoAmp for Windows (/speed?kb=0: how long it takes to
// answer), then a big one (/speed?kb=8192) read for WT_SECS seconds: KB a second.
// A movie over the WiFi needs its bytes over its length (sound alone about 12 KB/s
// at 96 kbit/s); this shows whether the WiFi gives that.
#include <stdio.h>
#include <string.h>
#include "wifitest.h"
#include "media.h"
#include "pclink.h"
#include "net/web.h"
#include "net/link.h"

static wt_state_t W;
static web_t *wp;
static int ph;                      // 0 answers, 1 speed
static uint32_t t_req, sec_t0, sec_bytes, now_ms;
static bool req_on, req_ok;

static bool body(web_t *w, const uint8_t *p, size_t n)
{
    (void)w; (void)p;
    if (ph == 1)
    {
        if (!W.first_at) { W.first_at = now_ms; sec_t0 = now_ms; }
        W.bytes += (uint32_t)n;
        sec_bytes += (uint32_t)n;
        W.last_at = now_ms;
    }
    return false;
}

static void done(web_t *w, bool ok) { (void)w; req_on = false; req_ok = ok; }

static bool ask(const char *what)
{
    char url[120];
    snprintf(url, sizeof url, "http://%s/speed?kb=%s", pclink_pc(), what);
    req_on = true;
    t_req = now_ms;
    if (!web_start(wp, url, NULL, 0, body, done, ph == 1)) { req_on = false; return false; }
    return true;
}

static void finish(const char *why)
{
    if (why) snprintf(W.err, sizeof W.err, "%s", why);
    if (req_on && wp) web_abort(wp);
    W.running = false;
    W.done = true;
}

void wt_start(void)
{
    memset(&W, 0, sizeof W);
    ph = 0;
    sec_bytes = 0;
    if (!pclink_pc()[0]) { finish("NO PC: THE MENU'S A"); return; }
    if (!wp) wp = media_web();
    if (!wp || web_busy(wp)) { finish("THE WIFI IS BUSY: AGAIN IN A MOMENT"); return; }
    W.running = true;
    ph = -1;                        // (the first request from wt_poll: its clock)
}

void wt_stop(void) { if (W.running) finish(NULL); }

void wt_poll(uint32_t now)
{
    now_ms = now;
    if (!W.running) return;
    if (ph < 0) { ph = 0; if (!ask("0")) finish("THE WIFI IS BUSY"); return; }
    if (wp && req_on) web_poll(wp);
    if (ph == 0)
    {
        if (req_on) return;
        if (!req_ok) { finish(pclink_net() ? "THE PC DOES NOT ANSWER (K: ITS MSX LINK)" : "NO WIFI"); return; }
        uint32_t ms = now - t_req;
        if (!W.pings || ms < W.ping_best) W.ping_best = ms;
        W.ping_sum += ms;
        if (++W.pings < WT_PINGS) { if (!ask("0")) finish("THE WIFI IS BUSY"); return; }
        ph = 1;
        if (!ask(link_usb() ? "16384" : "8192")) finish("THE WIFI IS BUSY");
        return;
    }
    // the speed: each second its KB
    if (W.first_at && now - sec_t0 >= 1000u && W.secs < WT_SECS)
    {
        uint16_t k = (uint16_t)(sec_bytes * 1000u / (now - sec_t0) / 1024u);
        W.sec[W.secs++] = k;
        W.now_kbs = k;
        if (W.secs == 1 || k < W.low) W.low = k;
        if (k > W.high) W.high = k;
        sec_bytes = 0;
        sec_t0 = now;
    }
    if (W.secs >= WT_SECS) { finish(NULL); return; }
    if (!req_on) finish(W.bytes ? NULL : "THE PC SENT NOTHING (PICOAMP 1.4?)");
    else if (!W.first_at && now - t_req > 15000u) finish("THE PC SENDS NOTHING");
}

const wt_state_t *wt_state(void) { return &W; }

uint32_t wt_avg_kbs(void)
{
    if (!W.first_at || W.last_at <= W.first_at + 500u) return 0;
    return (uint32_t)((uint64_t)W.bytes * 1000u / (W.last_at - W.first_at) / 1024u);
}
