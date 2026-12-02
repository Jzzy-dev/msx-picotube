// PicoTube - pclink.c - PicoAmp for Windows' screen over the WiFi (see pclink.h)
//
//   GET http://<PC>/video/sources    "<id> TAB <name>" lines: the list for the MSX
//   GET http://<PC>/video?src=<id>&mode=..&crop=..&bri=..
//                                    the stream (vstream.h), as long as it is shown
//                                    (again, with the new options, when they change:
//                                    M mode, Z crop, B / D brightness, S still)
//   GET http://<PC>/cmd?k=...        the keys: pause, seek, volume, next, previous
// The PC's address is typed on the MSX (W_TEXT) and kept in the flash.
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "pclink.h"
#include "pcview.h"
#include "proto.h"
#include "net/web.h"

#define MAX_SRC     30
#define LIST_MAX    4096
#include "shared.h"
#define PKT_MAX     SHARE_PKT_MAX
vs_dec  share_dec;
uint8_t share_pk[SHARE_PKT_MAX];
#define CMDQ        8

static web_t w_list, w_vid, w_cmd;
static bool web_ok, web_tried;
static char pc[40];

static char list_buf[LIST_MAX];
static size_t list_len;
static char src_id[MAX_SRC][24], src_name[MAX_SRC][40];
static int nsrc;

static int watching = -1;           // the list entry shown (-1: none)
static bool vid_on;                 // the stream is wanted
static bool restarting;             // stopped for new options: again at once
static int opt_mode;                // 0 SCREEN 5 small, 1 SCREEN 5 large, 2 SCREEN 8
static bool opt_crop = true;        // only the part that moves
static int opt_bri;                 // -2 .. +3
static int opt_still = 0;           // 0 .. 3 (vstream.h: vs_still; S)
static uint32_t retry_at;
static char vid_msg[40];

#define pk share_pk                 // (shared.h)
static uint8_t pk_hdr[3];
static size_t pk_got, pk_len;
static int pk_phase;                // 0 magic, 1 header, 2 payload, 3 skip
#define dec share_dec
static bool have_pic, new_pic;
static uint32_t pics, pics_t0, pics_n0;
static unsigned in_fps10;

static char cq[CMDQ][64];
static int cq_h, cq_t;

// ---------------------------------------------------------------- the PC's address
static void show_addr(void) { pt_status_str(ST_PCADDR, pc[0] ? pc : "(not set: A)", 32); }

static void set_addr(const char *typed)
{
    // "http://192.168.1.20:8765/" as PicoAmp shows it, or just the address
    const char *s = typed;
    while (*s == ' ') s++;
    if (!strncmp(s, "http://", 7)) s += 7;
    char a[40];
    int n = 0;
    while (*s && *s != '/' && *s != ' ' && n < (int)sizeof a - 7) a[n++] = *s++;
    a[n] = 0;
    if (n && !strchr(a, ':')) strcat(a, ":8765");
    snprintf(pc, sizeof pc, "%s", a);
    plat_save_pc(pc);
    show_addr();
}

void pclink_init(void)
{
    plat_load_pc(pc, sizeof pc);
    show_addr();
}

static bool net_ready(void);
const char *pclink_pc(void) { return pc; }
bool pclink_net(void) { return net_ready(); }

static bool net_ready(void)
{
    if (!web_tried)
    {
        web_tried = true;
        web_ok = web_init(&w_list) && web_init(&w_vid) && web_init(&w_cmd);
    }
    return web_ok;
}

static void fail(const char *why)
{
    pt_status_str(ST_MSG, why, 32);
    pt_status[ST_NET] = NET_FAILED;
}

static const char *err_text(web_t *w)
{
    static char t[32];
    if (web_error(w) == WEB_E_HTTP) snprintf(t, sizeof t, "THE PC SAID %u", web_http(w));
    else snprintf(t, sizeof t, "%s", web_error_text(w));
    return t;
}

// ---------------------------------------------------------------- the list
static bool list_body(web_t *w, const uint8_t *p, size_t n)
{
    (void)w;
    if (list_len + n >= LIST_MAX) n = LIST_MAX - 1 - list_len;
    memcpy(list_buf + list_len, p, n);
    list_len += n;
    list_buf[list_len] = 0;
    return false;
}

static void list_done(web_t *w, bool ok)
{
    if (!ok) { fail(err_text(w)); return; }
    nsrc = 0;
    char *t = (char *)(pt_buf + PT_TEXT_BANK * PT_BANK_SIZE);
    size_t o = 0;
    char *line = list_buf;
    while (*line && nsrc < MAX_SRC)
    {
        char *e = strchr(line, '\n');
        if (e) *e = 0;
        char *tab = strchr(line, '\t');
        if (tab)
        {
            *tab = 0;
            snprintf(src_id[nsrc], sizeof src_id[nsrc], "%.23s", line);
            snprintf(src_name[nsrc], sizeof src_name[nsrc], "%.39s", tab + 1);
            char key = (char)(nsrc < 9 ? '1' + nsrc : 'A' + nsrc - 9);
            o += (size_t)snprintf(t + o, PT_BANK_SIZE - o, " %c  %.70s\r\n", key, tab + 1);
            nsrc++;
        }
        if (!e) break;
        line = e + 1;
    }
    t[o] = 0;
    pt_status[ST_COUNT] = (uint8_t)nsrc;
    if (!nsrc) { fail("THE PC HAS NOTHING TO SHOW"); return; }
    pt_status[ST_NET] = NET_DONE;
}

static void start_list(void)
{
    if (!pc[0]) { fail("SET THE PC'S ADDRESS FIRST (A)"); return; }
    if (!net_ready()) { fail("NO WIFI"); return; }
    if (web_busy(&w_list)) web_abort(&w_list);
    list_len = 0;
    list_buf[0] = 0;
    char url[96];
    snprintf(url, sizeof url, "http://%s/video/sources", pc);
    if (!web_start(&w_list, url, NULL, 0, list_body, list_done, false)) fail("THE WIFI IS BUSY");
}

// ---------------------------------------------------------------- the stream
static unsigned pc_ms;              // the PC's time a picture (taking + making it)
static char pc_kind = '?';

static void packet(uint8_t type, const uint8_t *p, size_t n)
{
    if (type == 'T' && n >= 5)
    {
        unsigned ms = (unsigned)(p[0] | p[1] << 8) + (unsigned)(p[2] | p[3] << 8);
        pc_ms = (pc_ms * 3 + ms + 2) / 4;           // (smoothed)
        pc_kind = (char)p[4];
        return;
    }
    if (!vs_decode(&dec, type, p, n)) return;
    if (type == 'F') { have_pic = true; new_pic = true; pics++; }
}

static bool vid_body(web_t *w, const uint8_t *p, size_t n)
{
    (void)w;
    while (n)
    {
        if (pk_phase == 0)                      // "PTV1"
        {
            size_t k = 4 - pk_got < n ? 4 - pk_got : n;
            memcpy(pk + pk_got, p, k);
            pk_got += k; p += k; n -= k;
            if (pk_got == 4)
            {
                if (memcmp(pk, "PTV1", 4)) { snprintf(vid_msg, sizeof vid_msg, "NOT PICOTUBE'S STREAM"); return true; }
                pk_phase = 1;
                pk_got = 0;
            }
        }
        else if (pk_phase == 1)
        {
            pk_hdr[pk_got++] = *p++;
            n--;
            if (pk_got == 3)
            {
                pk_len = (size_t)pk_hdr[1] | (size_t)pk_hdr[2] << 8;
                pk_got = 0;
                pk_phase = pk_len > PKT_MAX ? 3 : 2;
                if (!pk_len) { packet(pk_hdr[0], pk, 0); pk_phase = 1; }
            }
        }
        else
        {
            size_t k = pk_len - pk_got < n ? pk_len - pk_got : n;
            if (pk_phase == 2) memcpy(pk + pk_got, p, k);
            pk_got += k; p += k; n -= k;
            if (pk_got == pk_len)
            {
                if (pk_phase == 2) packet(pk_hdr[0], pk, pk_len);
                pk_phase = 1;
                pk_got = 0;
            }
        }
    }
    return false;
}

static void vid_done(web_t *w, bool ok)
{
    (void)ok;
    if (restarting) { restarting = false; retry_at = plat_ms(); return; }
    if (!vid_msg[0]) snprintf(vid_msg, sizeof vid_msg, "THE PC STOPPED (%s)", web_error(w) ? err_text(w) : "END");
    retry_at = plat_ms() + 3000u;
}

static const char *const mode_q[3] = { "s5", "s5l", "s8" };
static const int mode_bw[3] = { 128, 192, 128 }, mode_bh[3] = { 106, 144, 106 };

static void restart(void)
{
    pt_status[ST_PCSCREEN] = opt_mode == 2 ? 8 : 5;
    if (web_busy(&w_vid)) { restarting = true; web_abort(&w_vid); }
    else retry_at = plat_ms();
}

static void start_vid(void)
{
    if (watching < 0 || !pc[0] || !net_ready()) return;
    if (web_busy(&w_vid)) return;
    pk_phase = 0;
    pk_got = 0;
    vid_msg[0] = 0;
    pc_ms = 0;
    pc_kind = '?';
    char url[96];
    snprintf(url, sizeof url, "http://%s/video?src=%s&mode=%s&crop=%d&bri=%d&still=%d", pc, src_id[watching],
             mode_q[opt_mode], opt_crop ? 1 : 0, opt_bri, opt_still);
    if (!web_start(&w_vid, url, NULL, 0, vid_body, vid_done, true)) retry_at = plat_ms() + 1000u;
}

static void watch(int i)
{
    if (i < 0 || i >= nsrc) { fail("NOT IN THE LIST"); return; }
    if (web_busy(&w_vid)) web_abort(&w_vid);
    memset(&dec, 0, sizeof dec);
    have_pic = new_pic = false;
    watching = i;
    vid_on = true;
    restarting = false;
    retry_at = 0;
    pt_status[ST_PCSCREEN] = opt_mode == 2 ? 8 : 5;
    vid_msg[0] = 0;
    snprintf(vid_msg, sizeof vid_msg, "CONNECTING...");
    pt_status[ST_NET] = NET_DONE;
    pcview_reset();
}

static void stop(void)
{
    vid_on = false;
    if (web_busy(&w_vid)) web_abort(&w_vid);
    watching = -1;
}

// ---------------------------------------------------------------- the keys
static void queue_cmd(const char *q)
{
    if ((cq_h + 1) % CMDQ == cq_t) return;
    snprintf(cq[cq_h], sizeof cq[cq_h], "%s", q);
    cq_h = (cq_h + 1) % CMDQ;
}

static bool cmd_body(web_t *w, const uint8_t *p, size_t n) { (void)w; (void)p; (void)n; return false; }
static void cmd_done(web_t *w, bool ok) { (void)w; (void)ok; }

static void key(int k)
{
    switch (k)
    {
    case ' ':           queue_cmd("k=toggle"); break;
    case 0x1C:          queue_cmd("k=seek&s=10"); break;        // right
    case 0x1D:          queue_cmd("k=seek&s=-10"); break;       // left
    case 0x1E:          queue_cmd("k=vol&d=5"); break;          // up
    case 0x1F:          queue_cmd("k=vol&d=-5"); break;         // down
    case 'n': case 'N': queue_cmd("k=next"); break;
    case 'p': case 'P': queue_cmd("k=prev"); break;
    // the picture: the mode, the part that moves, the brightness (a new stream)
    case 'm': case 'M': opt_mode = (opt_mode + 1) % 3; restart(); break;
    case 'z': case 'Z': opt_crop = !opt_crop; restart(); break;
    case 'b': case 'B': if (opt_bri < 3) { opt_bri++; restart(); } break;
    case 'd': case 'D': if (opt_bri > -2) { opt_bri--; restart(); } break;
    case 's': case 'S': opt_still = (opt_still + 1) % 4; restart(); break;
    default: break;
    }
}

// ---------------------------------------------------------------- core 1
void pclink_command(int c, uint8_t a)
{
    if (c == CMD_LIST) start_list();
    else if (c == CMD_WATCH) watch(a);
    else if (c == CMD_STOP) stop();
}

void pclink_key(int k) { if (watching >= 0) key(k); }

void pclink_poll(uint32_t now)
{
    char typed[40];
    if (pt_text(typed, sizeof typed)) set_addr(typed);


    if (web_ok)
    {
        web_poll(&w_list);
        web_poll(&w_vid);
        web_poll(&w_cmd);
        if (vid_on && !web_busy(&w_vid) && (int32_t)(now - retry_at) >= 0) start_vid();
        if (cq_t != cq_h && !web_busy(&w_cmd) && pc[0])
        {
            char url[128];
            snprintf(url, sizeof url, "http://%s/cmd?%s", pc, cq[cq_t]);
            cq_t = (cq_t + 1) % CMDQ;
            web_start(&w_cmd, url, NULL, 0, cmd_body, cmd_done, false);
        }
    }


    if (now - pics_t0 >= 1000u)
    {
        in_fps10 = (unsigned)((pics - pics_n0) * 10000u / (now - pics_t0));
        pics_t0 = now;
        pics_n0 = pics;
    }
}

bool pclink_frame(uint8_t *slot, int slot_no, uint32_t now, bool force, int mode)
{
    static uint32_t last;
    if (!new_pic && !force && now - last < 250u) return false;
    last = now;
    new_pic = false;

    char head[64], l1[40], l2[40];
    unsigned shown = pt_fps10(now);
    static const char *const mname[3] = { "S5", "S5L", "S8" };
    // a second's numbers: pictures in, frames out (taken), lost (replaced
    // before the MSX took them), the MSX's time a copy
    static uint32_t lost0, lost_t;
    static unsigned lost_s;
    if (now - lost_t >= 1000u) { uint32_t l = pt_lost(); lost_s = l - lost0; lost0 = l; lost_t = now; }
    snprintf(head, sizeof head, "IN%u OUT%u LOST%u MSX%uMS PC%uMS", (in_fps10 + 5) / 10, (shown + 5) / 10,
             lost_s, (unsigned)((pt_copy_us() + 500u) / 1000u), pc_ms);
    char opts[40];
    snprintf(opts, sizeof opts, "M:%s Z:%s B:%+d S:%d BYTES%u%%", mname[opt_mode], opt_crop ? "PART" : "ALL",
             opt_bri, opt_still, pcview_copied_pct());
    // the PC's info: "line 1\nline 2"
    const char *nl = strchr(dec.info, '\n');
    snprintf(l1, sizeof l1, "%.*s", nl ? (int)(nl - dec.info) : 32, dec.info);
    if (web_busy(&w_vid) && have_pic && !restarting) snprintf(l2, sizeof l2, "%.32s", nl ? nl + 1 : "");
    else snprintf(l2, sizeof l2, "%.32s", vid_msg[0] ? vid_msg : "CONNECTING...");
    const char *lines[5] = { head, l1, l2, "SPC PAUSE <> SEEK ^V VOL N/P ESC", opts };
    int screen = mode == VM_PC8 ? 8 : 5;
    // the picture only when it is for this screen (a new mode: until it comes)
    bool pic = have_pic && dec.screen == screen;
    int bw = mode_bw[opt_mode], bh = mode_bh[opt_mode];
    if ((screen == 8) != (opt_mode == 2)) { bw = 128; bh = 106; }
    pcview_frame(slot, slot_no, &dec, pic, lines, pt_claims(), screen, bw, bh, mode);
    return true;
}

#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
#include <stdio.h>
void pclink_debug(void)     // (the simulator)
{
    printf("  decoder: %dx%d screen %d pictures %u; opt mode %d crop %d bri %d; restarting %d busy %d\n",
           dec.w, dec.h, dec.screen, (unsigned)dec.pictures, opt_mode, opt_crop, opt_bri, restarting, web_busy(&w_vid));
}
#endif
