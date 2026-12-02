// PicoTube - tests/usb_sim.c - the cartridge's USB serial port in the simulator:
// a pty, with PicoAmp for Windows' test build (its USB cable, vesp.c) on the other
// side ($SIM_USB_PICOAMP, $SIM_USB_CFG: its program and config). Without them:
// no cable. With them the simulator keeps to real time (PicoAmp is real).
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include <time.h>
#include <signal.h>
#include <sys/wait.h>
#include "../pico/net/link.h"

static int m = -1;
static pid_t pa;
static bool tried;
static struct timespec t0;

static void start(void)
{
    tried = true;
    const char *bin = getenv("SIM_USB_PICOAMP"), *cfg = getenv("SIM_USB_CFG");
    if (!bin || !cfg) return;
    m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0 || grantpt(m) || unlockpt(m)) { m = -1; return; }
    struct termios t;
    if (!tcgetattr(m, &t)) { cfmakeraw(&t); tcsetattr(m, TCSANOW, &t); }
    fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
    const char *sl = ptsname(m);
    int s = open(sl, O_RDWR | O_NOCTTY);          // (raw too, before PicoAmp opens it)
    if (s >= 0 && !tcgetattr(s, &t)) { cfmakeraw(&t); tcsetattr(s, TCSANOW, &t); }
    pa = fork();
    if (pa == 0)
    {
        setenv("PICOAMP_USB", sl, 1);
        setenv("PICOAMP_CONFIG", cfg, 1);
        const char *log = getenv("SIM_USB_LOG");
        if (log) { int f = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) { dup2(f, 1); dup2(f, 2); } }
        execl(bin, bin, getenv("SIM_USB_SCRIPT") ? getenv("SIM_USB_SCRIPT") : "msxlink on; usb on; wait 600000", (char *)NULL);
        _exit(127);
    }
    if (s >= 0) close(s);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    printf("[usb] the cable: %s, PicoAmp %d\n", sl, (int)pa);
}

void usb_sim_end(void)
{
    if (pa > 0) { kill(pa, SIGTERM); waitpid(pa, NULL, 0); pa = 0; }
}

bool usb_sim_on(void) { if (!tried) start(); return m >= 0; }

// (with the cable, the simulated ms no faster than real ones)
void usb_sim_pace(unsigned sim_ms)
{
    if (!usb_sim_on()) return;
    struct timespec n;
    clock_gettime(CLOCK_MONOTONIC, &n);
    long real = (n.tv_sec - t0.tv_sec) * 1000L + (n.tv_nsec - t0.tv_nsec) / 1000000L;
    static unsigned base;
    static bool based;
    if (!based) { based = true; base = sim_ms; }
    long ahead = (long)(sim_ms - base) - real;
    if (ahead > 2) usleep((useconds_t)(ahead * 1000));
}

void cdc_hal_poll(void) { (void)usb_sim_on(); }
bool cdc_hal_connected(void) { return usb_sim_on(); }
size_t cdc_hal_write(const uint8_t *p, size_t n)
{
    if (m < 0) return 0;
    ssize_t k = write(m, p, n);
    return k > 0 ? (size_t)k : 0;
}
size_t cdc_hal_read(uint8_t *p, size_t n)
{
    if (m < 0) return 0;
    ssize_t k = read(m, p, n);
    return k > 0 ? (size_t)k : 0;
}
