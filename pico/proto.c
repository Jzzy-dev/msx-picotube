// PicoTube - video for the MSX2 with a PicoVerse 2350
// proto.c - frame slots and the MSX's writes (see proto.h)
#include <string.h>
#include "proto.h"

uint8_t pt_buf[PT_NBANKS * PT_BANK_SIZE];
volatile uint8_t pt_status[128];
uint8_t pt_rom[PT_ROM_SIZE];
uint8_t pt_font[2048];
volatile uint16_t pt_font_n;
volatile uint32_t pt_bank_base;

static volatile uint8_t req_mode;
static volatile uint8_t published = 0xFF, claimed = 0xFF;
static volatile uint8_t pub_seq;
static volatile uint32_t claims;
static volatile bool pub_taken = true;
static volatile uint32_t lost;
static volatile uint8_t take_slot[8], take_page[8];
static volatile uint32_t take_head, take_tail;
static volatile uint32_t take_us, copy_sum, copy_n;

static volatile uint32_t key_ring[32];
static volatile uint32_t key_head, key_tail;
static volatile uint8_t cmd_ring[8], cmd_arg_ring[8];
static volatile uint32_t cmd_head, cmd_tail;
static volatile uint8_t arg;
static volatile char text[40];
static volatile uint8_t text_len;
static volatile bool text_done;

void pt_status_str(int at, const char *s, int size)
{
    int i = 0;
    for (; s[i] && i < size - 1; i++) pt_status[at + i] = (uint8_t)s[i];
    for (; i < size; i++) pt_status[at + i] = 0;
}

void pt_init(const uint8_t *rom)
{
    memcpy(pt_rom, rom, sizeof pt_rom);
    memset((void *)pt_status, 0, sizeof pt_status);
    pt_status[ST_MAGIC0] = 'P';
    pt_status[ST_MAGIC1] = 'T';
    pt_status[ST_VERSION] = PT_VERSION;
    pt_status[ST_SLOTS] = PT_SLOTS;
    pt_status[ST_TAKEN_SLOT] = 0xFF;

    // the speed test's bank: fixed pseudo-random bytes
    uint8_t *tb = pt_buf + PT_TEST_MEM * PT_BANK_SIZE;
    uint32_t x = 0x12345678u;
    uint16_t sum = 0;
    for (uint32_t i = 0; i < PT_BANK_SIZE; i++)
    {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        tb[i] = (uint8_t)(x >> 7);
        sum = (uint16_t)(sum + tb[i]);
    }
    pt_status[ST_TESTSUM] = (uint8_t)sum;
    pt_status[ST_TESTSUM + 1] = (uint8_t)(sum >> 8);
    memset(pt_buf + PT_TEXT_MEM * PT_BANK_SIZE, 0, PT_BANK_SIZE);
    pt_bank_base = 0;
}

void PT_RAMFUNC(pt_write)(uint16_t addr, uint8_t data)
{
    switch (addr)
    {
    case W_BANK:
        // (slots 0 and 1: banks 0-7; the test and the text: 12, 13 in 8, 9 of the memory)
        pt_bank_base = (uint32_t)(data < 8u ? data : data == PT_TEST_BANK ? PT_TEST_MEM : data == PT_TEXT_BANK ? PT_TEXT_MEM : 0u) * PT_BANK_SIZE;
        break;
    case W_TAKE:
    {
        uint32_t s = pt_lock();
        uint8_t p = published;
        if (p < PT_SLOTS)
        {
            claimed = p;
            pt_status[ST_TAKEN_SLOT] = p;
            pt_status[ST_TAKEN_SEQ] = pub_seq;
            claims++;
            pub_taken = true;
            uint32_t h = take_head;
            if (h - take_tail < 8u) { take_slot[h & 7u] = p; take_page[h & 7u] = data < 3 ? data : 0; take_head = h + 1u; }
            take_us = pt_us();
        }
        else pt_status[ST_TAKEN_SLOT] = 0xFF;
        pt_unlock(s);
        break;
    }
    case W_MODE:
        req_mode = data < VM_COUNT ? data : VM_NONE;
        break;
    case W_KEY:
    {
        uint32_t h = key_head;
        if (h - key_tail < 32u) { key_ring[h & 31u] = data; key_head = h + 1u; }
        break;
    }
    case W_CLICK:
    {
        // a mouse click: the button, x, y; then one entry in the keys' queue
        static uint8_t cb[3], cn;
        cb[cn++] = data;
        if (cn == 3)
        {
            cn = 0;
            uint32_t h = key_head;
            if (h - key_tail < 32u) { key_ring[h & 31u] = PT_CLICK | (uint32_t)cb[0] << 16 | (uint32_t)cb[1] << 8 | cb[2]; key_head = h + 1u; }
        }
        if (cn == 1 && data == 0) cn = 0;   // (0: start again)
        break;
    }
    case W_HELLO:
        if (data == 0xA5) pt_font_n = 0;     // (its font comes next)
        break;
    case W_FONT:
        if (pt_font_n < 2048u) pt_font[pt_font_n++] = data;
        break;
    case W_TEXT:
        if (data == 0) text_done = true;
        else
        {
            if (text_done) { text_done = false; text_len = 0; }
            if (text_len < sizeof text - 1) text[text_len++] = (char)data;
        }
        break;
    case W_ARG:
        arg = data;
        break;
    case W_DONE:
        copy_sum += pt_us() - take_us;
        copy_n++;
        break;
    case W_CMD:
    {
        uint32_t h = cmd_head;
        if (h - cmd_tail < 8u) { cmd_ring[h & 7u] = data; cmd_arg_ring[h & 7u] = arg; cmd_head = h + 1u; }
        if (data == CMD_LIST || data == CMD_WATCH || data == CMD_LIST_SD || data == CMD_PLAY_SD || data == CMD_UP || data == CMD_RELIST)
        { pt_status[ST_NET] = NET_BUSY; pt_status[ST_KIND] = 0; }
        break;
    }
    default:
        break;
    }
}

int pt_key(void)
{
    if (key_tail == key_head) return -1;
    int k = (int)key_ring[key_tail & 31u];
    key_tail++;
    return k;
}

int pt_command(uint8_t *a)
{
    if (cmd_tail == cmd_head) return 0;
    int c = cmd_ring[cmd_tail & 7u];
    *a = cmd_arg_ring[cmd_tail & 7u];
    cmd_tail++;
    return c;
}

bool pt_text(char *out, int size)
{
    if (!text_done) return false;
    int n = text_len < size - 1 ? text_len : size - 1;
    for (int i = 0; i < n; i++) out[i] = text[i];
    out[n] = 0;
    text_done = false;
    text_len = 0;
    return true;
}

int pt_mode(void) { return req_mode; }

void pt_mode_reset(int mode)
{
    uint32_t s = pt_lock();
    published = 0xFF;
    claimed = 0xFF;
    pub_taken = true;
    take_tail = take_head;
    pt_status[ST_TAKEN_SLOT] = 0xFF;
    pt_unlock(s);
    pt_status[ST_MODE] = (uint8_t)mode;
}

int pt_begin_frame(void)
{
    uint32_t s = pt_lock();
    int slot = 0;
    while (slot == claimed || slot == published) slot++;
    pt_unlock(s);
    return slot < (int)PT_SLOTS ? slot : -1;
}

uint8_t *pt_slot(int slot) { return pt_buf + (uint32_t)slot * PT_SLOT_SIZE; }

void pt_publish(int slot)
{
    uint32_t s = pt_lock();
    if (published < PT_SLOTS && !pub_taken) lost++;
    pub_taken = false;
    published = (uint8_t)slot;
    pub_seq++;
    pt_status[ST_SEQ] = pub_seq;
    pt_unlock(s);
}

unsigned pt_fps10(uint32_t now_ms)
{
    static uint32_t t0, c0;
    static unsigned fps10;
    if (now_ms - t0 >= 1000u)
    {
        uint32_t n = claims - c0;
        fps10 = t0 ? (unsigned)(n * 10000u / (now_ms - t0)) : 0;
        t0 = now_ms;
        c0 = claims;
    }
    return fps10;
}

uint32_t pt_claims(void) { return claims; }

bool pt_take(int *slot, int *page)
{
    if (take_tail == take_head) return false;
    *slot = take_slot[take_tail & 7u];
    *page = take_page[take_tail & 7u];
    take_tail++;
    return true;
}

uint32_t pt_lost(void) { return lost; }

uint32_t pt_copy_us(void)
{
    static uint32_t s0, n0, avg;
    uint32_t s = copy_sum, n = copy_n;
    if (n - n0 >= 4u) { avg = (s - s0) / (n - n0); s0 = s; n0 = n; }
    return avg;
}

bool pt_publish_if(int slot, uint32_t claims_before, int mode)
{
    uint32_t s = pt_lock();
    bool ok = claims == claims_before && take_tail == take_head && req_mode == mode;
    if (ok)
    {
        if (published < PT_SLOTS && !pub_taken) lost++;
        pub_taken = false;
        published = (uint8_t)slot;
        pub_seq++;
        pt_status[ST_SEQ] = pub_seq;
    }
    pt_unlock(s);
    return ok;
}
