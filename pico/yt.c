// PicoTube - yt.c - YouTube through PicoAmp for Windows (see yt.h)
//
// PicoAmp runs yt-dlp and ffmpeg: /movies/yt/search?q= gives "y ID MS TITLE" a
// video ("e WHY": it failed; empty lines meanwhile), /movies/yt/get?id= starts
// making it, /movies/yt/status says how far ("PHASE PCT READY MS", NAME, what it
// does); the movie itself comes from /movies/yt/file?id= (netsrc, as it grows).
// One request at a time, on the web slot media.c lends (as fetch.c does).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "yt.h"
#include "media.h"
#include "pclink.h"
#include "net/web.h"

enum { Q_NONE, Q_SEARCH, Q_GET, Q_STATUS, Q_STOP, Q_DELETE, Q_KEEP, Q_LIST, Q_PLISTS, Q_PLIST };
static web_t *wp;
static int q, st = YT_IDLE;
static yt_add_fn add;
static char line[200], err[40], url[300];
static size_t ll;
static int n_lines, n_found;
static yt_status_t S;
static char kept[64];                   // keep's answer: the name in the movie folder, "": when made
static yt_list_fn list_add;
static bool got_preview;
static yt_pls_fn pls_add;
static yt_pl_fn pl_add_fn;
static int n_skipped;                // get's answer: "ok p" (an older PicoAmp: "ok", no preview)

static void got_line(void)
{
    line[ll] = 0;
    ll = 0;
    if (!line[0]) return;                       // (the PC's "still here")
    if (line[0] == 'e' && line[1] == ' ') { snprintf(err, sizeof err, "%s", line + 2); return; }
    if (q == Q_SEARCH && line[0] == 'y' && line[1] == ' ')
    {
        // y ID MS TITLE
        char *id = line + 2, *ms = strchr(id, ' '), *t = ms ? strchr(ms + 1, ' ') : NULL;
        if (!t) return;
        *ms++ = 0;
        *t++ = 0;
        if (add) add(t, id, (uint32_t)strtoul(ms, NULL, 10));
        n_found++;
        return;
    }
    if (q == Q_GET && !strcmp(line, "ok p")) { got_preview = true; n_lines++; return; }
    if (q == Q_GET || q == Q_DELETE) { if (!strcmp(line, "ok")) n_lines++; return; }
    if (q == Q_KEEP)
    {
        // "ok NAME" kept, "later" kept when it is made
        if (!strncmp(line, "ok ", 3)) { snprintf(kept, sizeof kept, "%s", line + 3); n_lines++; }
        else if (!strcmp(line, "later")) { kept[0] = 0; n_lines++; }
        return;
    }
    if (q == Q_PLISTS)
    {
        // "l NAME" a playlist
        if (line[0] == 'l' && line[1] == ' ' && line[2] && pls_add) { pls_add(line + 2); n_lines++; }
        return;
    }
    if (q == Q_PLIST)
    {
        // "t KIND MS REF NAME" (TABs between) an entry, "s N" N lines skipped (not for PicoTube)
        if (line[0] == 's' && line[1] == ' ') { n_skipped = atoi(line + 2); return; }
        if (line[0] != 't' || line[1] != '\t') return;
        char *f[5];
        int i = 0;
        f[i++] = line + 2;
        for (char *p = line + 2; *p && i < 5; p++) if (*p == '\t') { *p = 0; f[i++] = p + 1; }
        if (i < 4 || !f[0][0] || !strchr("mpuy", f[0][0]) || !f[2][0]) return;
        hist_t h;
        memset(&h, 0, sizeof h);
        h.kind = f[0][0];
        h.ms = (uint32_t)strtoul(f[1], NULL, 10);
        snprintf(h.ref, sizeof h.ref, "%s", f[2]);
        snprintf(h.name, sizeof h.name, "%s", i > 3 ? f[3] : f[2]);
        if (pl_add_fn) pl_add_fn(&h);
        n_lines++;
        return;
    }
    if (q == Q_LIST)
    {
        // "f SIZE MS NAME" a movie (d a folder, i how it was made: not here)
        char *end;
        if (line[0] != 'f' || line[1] != ' ') return;
        strtoul(line + 2, &end, 10);
        if (*end != ' ') return;
        uint32_t ms = (uint32_t)strtoul(end + 1, &end, 10);
        if (*end != ' ' || !end[1]) return;
        if (list_add) list_add(end + 1, ms);
        n_lines++;
        return;
    }
    if (q == Q_STATUS)
    {
        if (n_lines == 0)
        {
            int ready = 0;
            unsigned long ms = 0;
            S.phase[0] = 0;
            sscanf(line, "%11s %d %d %lu", S.phase, &S.pct, &ready, &ms);
            S.ready = ready != 0;
            S.ms = (uint32_t)ms;
        }
        else if (n_lines == 1) snprintf(S.name, sizeof S.name, "%s", line);
        else if (n_lines == 2) snprintf(S.msg, sizeof S.msg, "%s", line);
        n_lines++;
    }
}

static bool body(web_t *w, const uint8_t *p, size_t n)
{
    (void)w;
    for (size_t i = 0; i < n; i++)
    {
        if (p[i] == '\n') got_line();
        else if (p[i] != '\r' && ll + 1 < sizeof line) line[ll++] = (char)p[i];
    }
    return false;
}

static void done(web_t *w, bool ok)
{
    if (ll) got_line();
    bool http = !ok && web_error(w) == WEB_E_HTTP;
    if (http && (q == Q_LIST || q == Q_PLISTS) && web_http(w) == 404) ok = true;     // (no such folder yet, an older PicoAmp: nothing)
    else if (http && !err[0]) snprintf(err, sizeof err, "THE PC SAID %u", web_http(w));
    if (!ok && !err[0]) snprintf(err, sizeof err, "THE PC DOES NOT ANSWER");
    if ((q == Q_GET || q == Q_DELETE || q == Q_KEEP) && !n_lines && !err[0]) snprintf(err, sizeof err, "THE PC SAYS NO");
    if (q == Q_STATUS && n_lines < 1 && !err[0]) snprintf(err, sizeof err, "NO STATUS");
    st = err[0] ? YT_FAILED : YT_DONE;
    q = Q_NONE;
}

static bool ask(int what, const char *path, const char *arg, const char *more)
{
    if (st == YT_BUSY) return false;
    if (!pclink_pc()[0] || !pclink_net()) { snprintf(err, sizeof err, "NO PC (A: ITS ADDRESS)"); st = YT_FAILED; return false; }
    if (!wp) wp = media_web();
    if (!wp || web_busy(wp)) { snprintf(err, sizeof err, "THE WIFI IS BUSY"); st = YT_FAILED; return false; }
    char e[200] = "";
    if (arg && !web_escape(e, sizeof e, arg)) { snprintf(err, sizeof err, "TOO LONG"); st = YT_FAILED; return false; }
    snprintf(url, sizeof url, "http://%s/movies/%s%s%s", pclink_pc(), path, e, more ? more : "");
    err[0] = 0;
    ll = 0;
    n_lines = 0;
    q = what;
    st = YT_BUSY;
    if (!web_start(wp, url, NULL, 0, body, done, what == Q_SEARCH))
    {
        q = Q_NONE;
        st = YT_FAILED;
        snprintf(err, sizeof err, "THE WIFI IS BUSY");
        return false;
    }
    return true;
}

bool yt_search(const char *text, int page, yt_add_fn fn)
{
    char m[16];
    snprintf(m, sizeof m, "&p=%d", page);
    add = fn;
    n_found = 0;
    return ask(Q_SEARCH, "yt/search?q=", text, m);
}
bool yt_get(const char *id, const char *opts) { got_preview = false; return ask(Q_GET, "yt/get?id=", id, opts); }
bool yt_preview(void) { return got_preview; }
bool yt_ask_status(void) { return ask(Q_STATUS, "yt/status", NULL, NULL); }
bool yt_stop(void) { return ask(Q_STOP, "yt/stop", NULL, NULL); }
bool yt_delete(const char *rel) { return ask(Q_DELETE, "delete?path=", rel, NULL); }
bool yt_keep(const char *id) { return ask(Q_KEEP, "yt/keep?id=", id, NULL); }
bool yt_keep_path(const char *rel) { return ask(Q_KEEP, "keep?path=", rel, NULL); }
const char *yt_kept(void) { return kept; }
bool yt_list(const char *rel, yt_list_fn fn) { list_add = fn; return ask(Q_LIST, "list?path=", rel, NULL); }
int  yt_found(void) { return n_found; }
bool yt_plists(yt_pls_fn fn) { pls_add = fn; return ask(Q_PLISTS, "playlists", NULL, NULL); }
bool yt_plist(const char *name, yt_pl_fn fn) { pl_add_fn = fn; n_skipped = 0; return ask(Q_PLIST, "playlist?name=", name, NULL); }
int  yt_skipped(void) { return n_skipped; }
void yt_poll(void) { if (wp && st == YT_BUSY) web_poll(wp); }
bool yt_busy(void) { return wp && st == YT_BUSY; }
int  yt_state(void) { return st; }
const char *yt_error(void) { return err; }
const yt_status_t *yt_status(void) { return &S; }
