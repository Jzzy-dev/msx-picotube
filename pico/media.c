// PicoTube - media.c - movies on other computers in the house, as folders
// (from PicoAmp's engine/pva_media.c, Jzzy, which plays their music)
//
// Two kinds of source:
//  - PicoAmp for Windows (the PC's address, A): /movies/list?path=a/b gives a
//    folder of its movie folder (Videos\PicoTube), a line each ("d name",
//    "f size ms name"), and /movies/file?path=a/b/c.PTV a movie (Range: seeking).
//  - UPnP / DLNA media servers: an SSDP M-SEARCH for MediaServer:1 over the
//    ESP-01's UDP, each answer's description (its name, its ContentDirectory),
//    and ContentDirectory Browse for a folder: its containers and its .PTV
//    items (a server lists those only when it is set up to serve them).
// A folder's entries go to the caller's add() as they come.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "media.h"
#include "pclink.h"
#include "net/web.h"
#include "xml.h"

uint32_t plat_ms(void);

#define MAX_SRV     6u
#define NAME_LEN    40u
#define LOC_LEN     112u
#define STK_LEN     320u
#define PAGE        34u                 // a server's folder: as many as the MSX's list has keys
#define SEARCH_MS   2000u
#define T_UDP_MS    3000u
#define SEP         '\x1e'              // between the folders of the way down

enum { J_NONE, J_SEARCH, J_BROWSE };
enum { D_IDLE, D_OPEN, D_SEND, D_RCV, D_CLOSE, D_DESC, D_DESCING, D_ASK, D_ASKING };

static struct
{
    sx_t     a, b;
    uint8_t  st, d, uconn, sends, ci, ncand, nsrv, job, src;
    int8_t   web_st;
    bool     held, have_pc, d_named, title_lock, inited;
    uint16_t dlen, total, returned, got;
    uint32_t t0, sent, rcv_at;
    char     srv_name[MAX_SRV + 1][NAME_LEN];
    char     srv_ctl[MAX_SRV + 1][LOC_LEN];
    char     cand[MAX_SRV][96];
    char     stk[STK_LEN], n_stk[STK_LEN];
    char     d_name[NAME_LEN], d_type[72], d_ctl[LOC_LEN], d_base[LOC_LEN];
    bool     e_item;
    char     e_id[96], e_title[96], e_url[200], r_url[256], r_proto[64], r_size[12], r_dur[16];
    uint32_t e_size, e_ms;
    bool     e_ok;
    char     line[260];
    uint16_t ll;
    char     url[280], body[700], dgram[360];
    char     err[32];
    uint16_t pg_from;                   // PicoAmp's folder: from its pg_from-th, pg_n of them (0: all),
    uint8_t  pg_n;                      // in the order pg_sort ('n' 'd' 's' 'l' 'v'); "+ NEXT": more
    char     pg_sort;
    bool     pg_more;
} M;

static void pct(char *out, size_t n, const char *s);
static web_t w;                     // (fetch.c's too: media_web)
static esp_slot_t udp;
static media_add_fn add;

static void d_data(esp_slot_t *s, const uint8_t *p, size_t n)
{
    (void)s;
    size_t k = n;
    if (M.dlen + k >= sizeof M.dgram) k = sizeof M.dgram - 1u - M.dlen;
    memcpy(M.dgram + M.dlen, p, k);
    M.dlen = (uint16_t)(M.dlen + k);
    M.dgram[M.dlen] = 0;
}

static bool init(void)
{
    if (M.inited) return true;
    if (!web_init(&w)) return false;
    memset(&udp, 0, sizeof udp);
    udp.data = d_data;
    esp_register(&udp);
    M.inited = true;
    return true;
}

void media_movie_url(const char *ref, char *out, size_t n)
{
    if (ref[0] == '\x02') { snprintf(out, n, "http://%s/movies/yt/file?id=%s", pclink_pc(), ref + 1); return; }   // (YouTube's, as it is made)
    if (ref[0] == '\x03')                       // (PicoAmp's movie folder, by PicoTube's own address of the PC)
    {
        snprintf(out, n, "http://%s/movies/file?path=", pclink_pc());
        pct(out, n, ref + 1);
        return;
    }
    if (ref[0] != '\x01') { snprintf(out, n, "%s", ref); return; }
    snprintf(out, n, "%s/movies/file?path=", M.srv_ctl[0]);
    pct(out, n, ref + 1);
}

web_t *media_web(void) { return init() ? &w : NULL; }
int media_state(void) { return M.st; }
const char *media_error(void) { return M.err; }
int media_count(void) { return M.nsrv; }
const char *media_name(int i) { return i >= 0 && i < M.nsrv ? M.srv_name[i] : ""; }
bool media_at_top(void) { return !M.stk[0]; }
bool media_in_pc(void) { return M.src == 0 && M.have_pc && M.src < M.nsrv; }
void media_page(uint16_t from, uint8_t n, char sort) { M.pg_from = from; M.pg_n = n; M.pg_sort = sort; }
bool media_more(void) { return M.pg_more; }
void (*media_dated)(uint32_t day);
bool media_is_pc(int i) { return i == 0 && M.have_pc; }

static void web_done(web_t *ww, bool ok) { (void)ww; if (M.web_st) M.web_st = ok ? 1 : 2; }

static void end_job(int st, const char *err)
{
    if (M.held) { esp_release(); M.held = false; }
    if (M.job == J_SEARCH) esp_clear(&udp);
    M.d = D_IDLE;
    M.job = J_NONE;
    M.st = st;
    snprintf(M.err, sizeof M.err, "%s", err ? err : "");
}

void media_cancel(void)
{
    if (M.job == J_NONE) return;
    if (M.web_st) { web_abort(&w); M.web_st = 0; }
    end_job(MEDIA_IDLE, NULL);
}

// ---------------------------------------------------------------- URLs
static bool split_url(const char *u, char *base, size_t bn)
{
    const char *p = strstr(u, "://");
    if (!p) return false;
    const char *e = strchr(p + 3, '/');
    size_t k = e ? (size_t)(e - u) : strlen(u);
    if (k >= bn) return false;
    memcpy(base, u, k);
    base[k] = 0;
    return true;
}

static void resolve(char *out, size_t n, const char *base, const char *rel)
{
    if (strstr(rel, "://")) { snprintf(out, n, "%s", rel); return; }
    char root[LOC_LEN];
    if (!split_url(base, root, sizeof root)) { out[0] = 0; return; }
    if (rel[0] == '/') { snprintf(out, n, "%s%s", root, rel); return; }
    snprintf(out, n, "%s", base);
    char *q = strchr(out + strlen(root), '?');
    if (q) *q = 0;
    char *s = strrchr(out + strlen(root), '/');
    if (s) s[1] = 0; else { size_t l = strlen(out); if (l + 1 < n) { out[l] = '/'; out[l + 1] = 0; } }
    size_t l = strlen(out);
    snprintf(out + l, n - l, "%s", rel);
}

static void pct(char *out, size_t n, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = strlen(out);
    for (; *s && o + 4 < n; s++)
    {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' || c == '/')
            out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

static void xml_esc(char *out, size_t n, const char *s)
{
    size_t o = strlen(out);
    for (; *s && o + 7 < n; s++)
    {
        const char *r = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '"' ? "&quot;" : NULL;
        if (r) { memcpy(out + o, r, strlen(r)); o += strlen(r); }
        else out[o++] = *s;
    }
    out[o] = 0;
}

static const char *last_of(const char *stk)
{
    const char *s = strrchr(stk, SEP);
    return s ? s + 1 : stk;
}

// a name for the MSX's font: ASCII, accents left out
static void ascii(char *o, size_t n, const char *s)
{
    static const char l1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 1 < n; )
    {
        uint32_t c = *p++;
        if (c >= 0xC0)
        {
            int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            c &= more == 3 ? 7 : more == 2 ? 15 : 31;
            while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
        }
        o[k++] = c < 0x80 && c >= 0x20 ? (char)c : c >= 0xC0 && c <= 0xFF ? l1[c - 0xC0] : '?';
    }
    o[k] = 0;
}

static bool ends_ptv(const char *s, size_t n)
{
    return n >= 4 && s[n - 4] == '.' && (s[n - 3] | 32) == 'p' && (s[n - 2] | 32) == 't' && (s[n - 1] | 32) == 'v';
}

// ---------------------------------------------------------------- the search
static void add_cand(const char *loc)
{
    if (!loc[0] || strlen(loc) >= sizeof M.cand[0] || M.ncand >= MAX_SRV) return;
    for (uint8_t i = 0; i < M.ncand; i++) if (!strcmp(M.cand[i], loc)) return;
    snprintf(M.cand[M.ncand++], sizeof M.cand[0], "%s", loc);
}

static void d_datagram(void)
{
    for (char *l = M.dgram; l && *l; )
    {
        if (!strncmp(l, "LOCATION:", 9) || !strncmp(l, "Location:", 9) || !strncmp(l, "location:", 9))
        {
            char v[LOC_LEN];
            const char *s = l + 9;
            while (*s == ' ') s++;
            size_t k = strcspn(s, "\r\n");
            if (k < sizeof v) { memcpy(v, s, k); v[k] = 0; add_cand(v); }
        }
        l = strchr(l, '\n');
        if (l) l++;
    }
}

static void d_send(void)
{
    static const char msg[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                              "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
    uint8_t a[7] = { M.uconn, 239, 255, 255, 250, (uint8_t)(1900 & 0xFF), (uint8_t)(1900 >> 8) };
    esp_request(&udp, ESP_FN_UDPSEND, a, 7, (const uint8_t *)msg, sizeof msg - 1u, T_UDP_MS);
    M.sent = plat_ms();
    M.sends++;
    M.d = D_SEND;
}

static void put(char *b, size_t size, char c) { put_c(b, size, c); }

static void ds_text(sx_t *x, char c)
{
    if (!strcmp(x->el, "friendlyName")) { if (!M.d_named) put(M.d_name, NAME_LEN, c); }
    else if (!strcmp(x->el, "URLBase")) put(M.d_base, LOC_LEN, c);
    else if (!strcmp(x->el, "serviceType")) put(M.d_type, sizeof M.d_type, c);
    else if (!strcmp(x->el, "controlURL")) put(M.line, sizeof M.line, c);
}

static void ds_tagend(sx_t *x)
{
    if (x->closing && !strcmp(x->tag, "friendlyName")) M.d_named = true;
    else if (!strcmp(x->tag, "service"))
    {
        if (x->closing && strstr(M.d_type, "ContentDirectory") && !M.d_ctl[0]) snprintf(M.d_ctl, LOC_LEN, "%s", M.line);
        M.d_type[0] = 0;
        M.line[0] = 0;
    }
}

static bool ds_body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    for (size_t i = 0; i < n; i++) sx_byte(&M.a, (char)p[i]);
    return false;
}

static void desc_done(void)
{
    if (!M.d_ctl[0] || M.nsrv > MAX_SRV) return;
    char ctl[LOC_LEN];
    resolve(ctl, sizeof ctl, M.d_base[0] ? M.d_base : M.cand[M.ci], M.d_ctl);
    if (!ctl[0]) return;
    for (uint8_t i = 0; i < M.nsrv; i++) if (!strcmp(M.srv_ctl[i], ctl)) return;
    char nm[NAME_LEN];
    ascii(nm, sizeof nm, M.d_name[0] ? M.d_name : "Media server");
    for (uint8_t i = 0; i < M.nsrv; i++)
        if (!strcmp(M.srv_name[i], nm))
        {
            char h[LOC_LEN];
            if (split_url(ctl, h, sizeof h)) { size_t l = strlen(nm); snprintf(nm + l, sizeof nm - l, " (%s)", strstr(h, "://") ? strstr(h, "://") + 3 : h); }
            break;
        }
    snprintf(M.srv_name[M.nsrv], NAME_LEN, "%s", nm);
    snprintf(M.srv_ctl[M.nsrv], LOC_LEN, "%s", ctl);
    M.nsrv++;
}

bool media_search(const char *pc)
{
    if (!init()) { end_job(MEDIA_FAILED, "NO WIFI"); return false; }
    media_cancel();
    M.nsrv = M.ncand = 0;
    M.src = 0xFF;
    M.have_pc = false;
    M.stk[0] = 0;
    if (pc && pc[0] && strlen(pc) + 8 < LOC_LEN)
    {
        snprintf(M.srv_name[0], NAME_LEN, "PicoAmp on the PC");
        snprintf(M.srv_ctl[0], LOC_LEN, "http://%s", pc);
        M.nsrv = 1;
        M.have_pc = true;
    }
    M.job = J_SEARCH;
    M.st = MEDIA_BUSY;
    M.err[0] = 0;
    if (!esp_acquire()) { M.d = D_DESC; M.ci = 0; return true; }          // (the PC alone)
    M.held = true;
    uint8_t a[3] = { 0xFF, 0xFF, 1 };       // a port of its choice, transient
    esp_request(&udp, ESP_FN_UDPOPEN, a, 3, NULL, 0, T_UDP_MS);
    M.d = D_OPEN;
    M.t0 = plat_ms();
    return true;
}

static void search_poll(void)
{
    uint32_t now = plat_ms();
    if (M.d != D_DESC && M.d != D_DESCING) esp_io();
    switch (M.d)
    {
        case D_OPEN:
            if (!esp_finished(&udp)) return;
            if (udp.rsp_timeout || udp.rc || udp.pgot < 1)
            {
                esp_clear(&udp);            // (an ESP firmware without UDP: the PC alone)
                if (M.held) { esp_release(); M.held = false; }
                M.d = D_DESC;
                M.ci = 0;
                return;
            }
            M.uconn = udp.pfirst[0];
            esp_clear(&udp);
            M.sends = 0;
            d_send();
            return;
        case D_SEND:
            if (!esp_finished(&udp)) return;
            esp_clear(&udp);
            M.d = D_RCV;
            M.rcv_at = now;
            return;
        case D_RCV:
            if (udp.want_fn == ESP_FN_UDPRCV)
            {
                if (!esp_finished(&udp)) return;
                bool got = !udp.rsp_timeout && udp.rc == 0 && udp.pgot > 6;
                esp_clear(&udp);
                if (got) { d_datagram(); M.rcv_at = now; }
                else M.rcv_at = now + 60u;
            }
            if (now - M.t0 >= SEARCH_MS)
            {
                uint8_t a = M.uconn;
                esp_request(&udp, ESP_FN_UDPCLOSE, &a, 1, NULL, 0, T_UDP_MS);
                M.d = D_CLOSE;
                return;
            }
            if (M.sends < 3 && now - M.sent >= 600u) { d_send(); return; }
            if ((int32_t)(now - M.rcv_at) >= 0)
            {
                uint8_t a[3] = { M.uconn, 0x00, 0x04 };
                M.dlen = 0;
                M.dgram[0] = 0;
                esp_request(&udp, ESP_FN_UDPRCV, a, 3, NULL, 0, T_UDP_MS);
            }
            return;
        case D_CLOSE:
            if (!esp_finished(&udp)) return;
            esp_clear(&udp);
            if (M.held) { esp_release(); M.held = false; }
            M.ci = 0;
            M.d = D_DESC;
            return;
        case D_DESC:
            if (M.ci >= M.ncand) { end_job(MEDIA_DONE, NULL); return; }
            if (web_busy(&w)) return;
            M.d_name[0] = M.d_type[0] = M.d_ctl[0] = M.d_base[0] = M.line[0] = 0;
            M.d_named = false;
            sx_reset(&M.a);
            M.a.text = ds_text;
            M.a.attr = NULL;
            M.a.tagend = ds_tagend;
            if (web_start(&w, M.cand[M.ci], NULL, 0, ds_body, web_done, false)) { M.web_st = -1; M.d = D_DESCING; }
            else M.ci++;
            return;
        case D_DESCING:
            if (M.web_st <= 0) return;
            if (M.web_st == 1) desc_done();
            M.web_st = 0;
            M.ci++;
            M.d = D_DESC;
            return;
    }
}

// ---------------------------------------------------------------- a folder
static void e_clear(void)
{
    M.e_id[0] = M.e_title[0] = M.e_url[0] = 0;
    M.r_url[0] = M.r_proto[0] = M.r_size[0] = M.r_dur[0] = 0;
    M.e_size = M.e_ms = 0;
    M.e_ok = false;
    M.title_lock = false;
}

static void emit(const char *name, const char *ref, char kind, uint32_t size, uint32_t ms)
{
    if (!add || !name[0]) return;
    char nm[64];
    ascii(nm, sizeof nm, name);
    if (kind == 'n')
    {
        size_t l = strlen(nm);
        if (ends_ptv(nm, l)) nm[l - 4] = 0;         // (the name without .PTV)
    }
    if (add(nm, ref, kind, size, ms)) M.got++;
}

static void b_text(sx_t *x, char c)
{
    if (!strcmp(x->el, "title")) { if (!M.title_lock) put(M.e_title, sizeof M.e_title, c); }
    else if (!strcmp(x->el, "res")) put(M.r_url, sizeof M.r_url, c);
}

static void b_attr(sx_t *x, char c)
{
    if ((!strcmp(x->tag, "container") || !strcmp(x->tag, "item")) && !strcmp(x->an, "id")) put(M.e_id, sizeof M.e_id, c);
    else if (!strcmp(x->tag, "res") && !strcmp(x->an, "protocolInfo")) put(M.r_proto, sizeof M.r_proto, c);
    else if (!strcmp(x->tag, "res") && !strcmp(x->an, "size")) put(M.r_size, sizeof M.r_size, c);
    else if (!strcmp(x->tag, "res") && !strcmp(x->an, "duration")) put(M.r_dur, sizeof M.r_dur, c);
}

static void b_tagend(sx_t *x)
{
    if (!x->closing && (!strcmp(x->tag, "container") || !strcmp(x->tag, "item")))
    {
        char id[96];
        snprintf(id, sizeof id, "%s", M.e_id);
        e_clear();
        snprintf(M.e_id, sizeof M.e_id, "%s", id);
        M.e_item = !strcmp(x->tag, "item");
        return;
    }
    if (x->closing && !strcmp(x->tag, "title") && M.e_title[0]) { M.title_lock = true; return; }
    if (!x->closing && !strcmp(x->tag, "res") && !x->empty) return;
    if ((x->closing || x->empty) && !strcmp(x->tag, "res"))
    {
        // a PicoTube movie: its address (or its title) ends in .PTV, or its type says so
        char *u = M.r_url;
        while (*u == ' ' || *u == '\n' || *u == '\r' || *u == '\t') u++;
        size_t l = strlen(u);
        while (l && (u[l - 1] == ' ' || u[l - 1] == '\n' || u[l - 1] == '\r' || u[l - 1] == '\t')) u[--l] = 0;
        size_t q = strcspn(u, "?");
        bool ptv = ends_ptv(u, q) || ends_ptv(M.e_title, strlen(M.e_title)) || strstr(M.r_proto, "picotube");
        if (!M.e_ok && ptv && l && l < sizeof M.e_url && !strncmp(u, "http://", 7))
        {
            snprintf(M.e_url, sizeof M.e_url, "%s", u);
            M.e_size = (uint32_t)strtoul(M.r_size, NULL, 10);
            // duration "H:MM:SS(.FFF)"
            unsigned hh = 0, mm = 0, ss = 0;
            if (sscanf(M.r_dur, "%u:%u:%u", &hh, &mm, &ss) == 3) M.e_ms = ((hh * 60u + mm) * 60u + ss) * 1000u;
            M.e_ok = true;
        }
        M.r_url[0] = M.r_proto[0] = M.r_size[0] = M.r_dur[0] = 0;
        return;
    }
    if (x->closing && !strcmp(x->tag, "container"))
    {
        if (M.e_id[0]) emit(M.e_title, M.e_id, 'd', 0, 0);
        e_clear();
        return;
    }
    if (x->closing && !strcmp(x->tag, "item"))
    {
        if (M.e_ok) emit(M.e_title, M.e_url, 'n', M.e_size, M.e_ms);
        e_clear();
    }
}

static void a_text(sx_t *x, char c)
{
    if (!strcmp(x->el, "Result")) sx_byte(&M.b, c);
    else if (!strcmp(x->el, "TotalMatches") && c >= '0' && c <= '9') M.total = (uint16_t)(M.total * 10u + (uint16_t)(c - '0'));
    else if (!strcmp(x->el, "NumberReturned") && c >= '0' && c <= '9') M.returned = (uint16_t)(M.returned * 10u + (uint16_t)(c - '0'));
}

static bool soap_body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    for (size_t i = 0; i < n; i++) sx_byte(&M.a, (char)p[i]);
    return false;
}

void (*media_made)(int screen, int bw, int bh, unsigned snd_kbps, unsigned limit_kbs, unsigned avg_kbs);

// the PC's list: "d name" / "f size ms name" / "i SCREEN W H SOUND LIMIT AVG" (how the one before was made)
static void pc_line(void)
{
    M.line[M.ll] = 0;
    M.ll = 0;
    char *l = M.line;
    size_t n = strlen(l);
    while (n && (l[n - 1] == '\r' || l[n - 1] == ' ')) l[--n] = 0;
    if (n < 3 || l[1] != ' ') return;
    char path[STK_LEN + 260];
    if (l[0] == 'i')
    {
        int sc = 0, w = 0, h = 0;
        unsigned sn = 0, li = 0, av = 0;
        if (sscanf(l + 2, "%d %d %d %u %u %u", &sc, &w, &h, &sn, &li, &av) >= 3 && media_made) media_made(sc, w, h, sn, li, av);
        return;
    }
    if (l[0] == '+') { M.pg_more = true; return; }
    if (l[0] == 't')
    {
        if (media_dated) media_dated((uint32_t)strtoul(l + 2, NULL, 10));
        return;
    }
    if (l[0] == 'd')
    {
        emit(l + 2, l + 2, 'd', 0, 0);
        return;
    }
    if (l[0] != 'f') return;
    char *end;
    uint32_t size = (uint32_t)strtoul(l + 2, &end, 10);
    if (*end != ' ') return;
    uint32_t ms = (uint32_t)strtoul(end + 1, &end, 10);
    if (*end != ' ') return;
    const char *name = end + 1;
    if (!ends_ptv(name, strlen(name))) return;
    // (its address is made when it plays: media_movie_url; the list keeps the way to it)
    snprintf(path, sizeof path, "\x01%s%s%s", M.n_stk, M.n_stk[0] ? "/" : "", name);
    for (char *p = path; *p; p++) if (*p == SEP) *p = '/';
    if (strlen(path) >= 168) return;
    emit(name, path, 'n', size, ms);
}

static bool pc_body(web_t *ww, const uint8_t *p, size_t n)
{
    (void)ww;
    for (size_t i = 0; i < n; i++)
    {
        if (p[i] == '\n') pc_line();
        else if (M.ll + 1u < sizeof M.line) M.line[M.ll++] = (char)p[i];
    }
    return false;
}

static bool ask(void)
{
    M.total = M.returned = 0;
    if (M.src == 0 && M.have_pc)
    {
        snprintf(M.url, sizeof M.url, "%s/movies/list?path=", M.srv_ctl[0]);
        char path[STK_LEN];
        snprintf(path, sizeof path, "%s", M.n_stk);
        for (char *p = path; *p; p++) if (*p == SEP) *p = '/';
        pct(M.url, sizeof M.url, path);
        size_t ul = strlen(M.url);
        if (M.pg_n) snprintf(M.url + ul, sizeof M.url - ul, "&from=%u&n=%u&sort=%c", M.pg_from, M.pg_n, M.pg_sort ? M.pg_sort : 'n');
        M.pg_more = false;
        M.ll = 0;
        if (!web_start(&w, M.url, NULL, 0, pc_body, web_done, false)) return false;
        M.web_st = -1;
        return true;
    }
    const char *id = M.n_stk[0] ? last_of(M.n_stk) : "0";
    snprintf(M.body, sizeof M.body,
             "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:Browse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\">"
             "<ObjectID>");
    xml_esc(M.body, sizeof M.body, id);
    size_t l = strlen(M.body);
    int n = snprintf(M.body + l, sizeof M.body - l,
                     "</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>0</StartingIndex>"
                     "<RequestedCount>%u</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>", PAGE);
    if (n <= 0 || l + (size_t)n >= sizeof M.body) return false;
    sx_reset(&M.a);
    sx_reset(&M.b);
    M.a.text = a_text; M.a.attr = NULL; M.a.tagend = NULL;
    M.b.text = b_text; M.b.attr = b_attr; M.b.tagend = b_tagend;
    e_clear();
    if (!web_start_x(&w, M.srv_ctl[M.src], M.body, l + (size_t)n, "text/xml; charset=\"utf-8\"",
                     "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\n", soap_body, web_done, false))
        return false;
    M.web_st = -1;
    return true;
}

static void browse(void)
{
    M.got = 0;
    M.job = J_BROWSE;
    M.st = MEDIA_BUSY;
    M.err[0] = 0;
    M.d = D_ASK;
}

bool media_open(int i, media_add_fn fn)
{
    if (M.job != J_NONE || i < 0 || i >= M.nsrv) return false;
    add = fn;
    M.src = (uint8_t)i;
    M.n_stk[0] = 0;
    browse();
    return true;
}

bool media_enter(const char *id, media_add_fn fn)
{
    if (M.job != J_NONE || M.src >= M.nsrv) return false;
    if (strlen(M.stk) + strlen(id) + 2u > STK_LEN) return false;
    add = fn;
    snprintf(M.n_stk, STK_LEN, "%s%s%s", M.stk, M.stk[0] ? "\x1e" : "", id);
    browse();
    return true;
}

bool media_again(media_add_fn fn)
{
    if (M.job != J_NONE || M.src >= M.nsrv) return false;
    add = fn;
    snprintf(M.n_stk, STK_LEN, "%s", M.stk);
    browse();
    return true;
}

bool media_up(media_add_fn fn)
{
    if (M.job != J_NONE || M.src >= M.nsrv || !M.stk[0]) return false;
    add = fn;
    snprintf(M.n_stk, STK_LEN, "%s", M.stk);
    char *s = strrchr(M.n_stk, SEP);
    if (s) *s = 0; else M.n_stk[0] = 0;
    browse();
    return true;
}

static void browse_poll(void)
{
    switch (M.d)
    {
        case D_ASK:
            if (web_busy(&w)) return;
            if (!ask()) { end_job(MEDIA_FAILED, "THE WIFI IS BUSY"); return; }
            M.d = D_ASKING;
            return;
        case D_ASKING:
        {
            if (M.web_st <= 0) return;
            bool ok = M.web_st == 1;
            M.web_st = 0;
            if (!ok)
            {
                char e[32];
                if (web_error(&w) == WEB_E_HTTP) snprintf(e, sizeof e, "THE SERVER SAID %u", web_http(&w));
                else snprintf(e, sizeof e, "%s", web_error_text(&w));
                end_job(MEDIA_FAILED, e);
                return;
            }
            if (M.src == 0 && M.have_pc && M.ll) pc_line();
            snprintf(M.stk, STK_LEN, "%s", M.n_stk);
            end_job(MEDIA_DONE, NULL);
            return;
        }
    }
}

void media_poll(void)
{
    if (!M.inited) return;
    web_poll(&w);
    if (M.job == J_SEARCH) search_poll();
    else if (M.job == J_BROWSE) browse_poll();
}
