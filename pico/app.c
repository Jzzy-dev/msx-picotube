// PicoTube - app.c - core 1: the commands and keys from the MSX, the mode it
// asked for, and its frames (the PC's screen, a movie from the card, the test
// video)
#include "app.h"
#include "net/link.h"
#include "proto.h"
#include "render.h"
#include "pclink.h"
#include "pcview.h"
#include "movie.h"
#include "sound.h"
#include "pva/pva_internal.h"

void app_init(void)
{
    render_init();
    pclink_init();
    snd_init();
    pva_viz_init();            // (the player's spectrum, from the sound)
}

// Core 1 rests between its rounds while nothing plays or loads (PicoAmp's way, 50 us):
// running flat out, its rounds were a steady rhythm of a few kHz on the cartridge's
// supply that some MSXes let into their sound (a high tone, another for every screen)
bool app_idle(void)
{
    int m = pt_mode();
    return !movie_busy() && !(m == VM_PC && !movie_active());
}

void app_poll(uint32_t now)
{
    link_poll(now);            // (USB: PicoAmp as the ESP, when the PC opens the port)
    static int cur = -1;
    static uint32_t frame;
    static bool force;

    uint8_t a;
    int c;
    while ((c = pt_command(&a)) != 0)
    {
        if (c == CMD_BYE) plat_to_picoamp(20);
        else if (c == CMD_LIST_SD || c == CMD_PLAY_SD || c == CMD_UP || c == CMD_RELIST || c == CMD_PLAYER) movie_command(c, a);
        else if (c == CMD_STOP) { pclink_command(c, a); movie_command(c, a); }
        else pclink_command(c, a);
    }
    int k;
    while ((k = pt_key()) >= 0)
    {
        if (k & PT_CLICK) { if (movie_active()) movie_click((k >> 16) & 0xFF, (k >> 8) & 0xFF, k & 0xFF, pt_mode()); }
        else if (movie_active()) movie_key(k);
        else pclink_key(k);
    }
    pclink_poll(now);
    movie_poll(now);

    int m = pt_mode();
    bool pc = m == VM_PC || m == VM_PC8 || m == VM_BROWSE;
    // the frames the MSX took, and the pages they went to
    int ts, tp;
    while (pt_take(&ts, &tp)) if (pc && m == cur) pcview_take(pt_slot(ts), ts, tp);

    if (m != cur)
    {
        cur = m;
        pt_mode_reset(m);
        if (pc) pcview_reset();
        force = true;
    }
    if (m == VM_NONE) return;
    int s = pt_begin_frame();
    if (s < 0) return;
    if (!pc)
    {
        render_frame(pt_slot(s), m, now, frame++, pt_fps10(now));
        if (pt_mode() == m) pt_publish(s);
        return;
    }
    for (int tries = 0; tries < 4; tries++)
    {
        uint32_t c0 = pt_claims();
        bool made = movie_active() ? movie_frame(pt_slot(s), s, now, force, m)
                                   : pclink_frame(pt_slot(s), s, now, force, m);
        if (!made) return;
        if (pt_publish_if(s, c0, m)) { force = false; return; }
        // a take came in meanwhile: what the pages show changed, so again
        while (pt_take(&ts, &tp)) pcview_take(pt_slot(ts), ts, tp);
        if (pt_mode() != m) return;
        force = true;
    }
}
