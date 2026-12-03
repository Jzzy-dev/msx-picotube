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

enum { Q_NONE, Q_SEARCH, Q_GET, Q_STATUS, Q_STOP, Q_DELETE };
static web_t *wp;
static int q, st = YT_IDLE;
static yt_add_fn add;
static char line[200], err[40], url[300];
static size_t ll;
static int n_lines, n_found;
static yt_status_t S;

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
    if (q == Q_GET || q == Q_DELETE) { if (!strcmp(line, "ok")) n_lines++; return; }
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
    (void)w;
    if (ll) got_line();
    if (!ok && !err[0]) snprintf(err, sizeof err, "THE PC DOES NOT ANSWER");
    if ((q == Q_GET || q == Q_DELETE) && !n_lines && !err[0]) snprintf(err, sizeof err, "THE PC SAYS NO");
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
bool yt_get(const char *id, const char *opts) { return ask(Q_GET, "yt/get?id=", id, opts); }
bool yt_ask_status(void) { return ask(Q_STATUS, "yt/status", NULL, NULL); }
bool yt_stop(void) { return ask(Q_STOP, "yt/stop", NULL, NULL); }
bool yt_delete(const char *rel) { return ask(Q_DELETE, "delete?path=", rel, NULL); }
int  yt_found(void) { return n_found; }
void yt_poll(void) { if (wp && st == YT_BUSY) web_poll(wp); }
bool yt_busy(void) { return wp && st == YT_BUSY; }
int  yt_state(void) { return st; }
const char *yt_error(void) { return err; }
const yt_status_t *yt_status(void) { return &S; }
