// PicoTube - video for the MSX2 with a PicoVerse 2350
// main.c - firmware 1.1
//
// Core 0: the MSX cartridge bus (proto.h). Every read of 4000h-BFFFh is
// answered from RAM; the MSX's writes go to pt_write().
// Core 1: the WiFi (the ESP-01, PicoAmp for Windows' screen), the test video,
// the frames (app.c).
//
// The bus PIO programs and pin setup come from Cristiano Goncalves'
// PicoVerse loadrom firmware (CC BY-NC-SA 4.0), as in PicoSing.
//
// This work is licensed under a "Creative Commons Attribution-NonCommercial-
// ShareAlike 4.0 International License".

#include <string.h>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/timer.h"
#include "hardware/flash.h"
#include "hardware/uart.h"
#include "hardware/irq.h"

#include "msx_bus.pio.h"
#include "proto.h"
#include "app.h"
#include "pclink.h"
#include "net/net_int.h"
#include "net/link.h"
#include "msx_rom.h"          // generated from msx/picotube.asm: msx_rom[16384]

#define PIN_A0      0
#define PIN_A15     15
#define PIN_D0      16
#define PIN_D7      23
#define PIN_RD      24
#define PIN_WR      25
#define PIN_IORQ    26
#define PIN_SLTSL   27
#define PIN_WAIT    28
#define PIN_BUSSDIR 37

static spin_lock_t *lock;

uint32_t __not_in_flash_func(pt_us)(void) { return timer_hw->timerawl; }
uint32_t __not_in_flash_func(pt_lock)(void) { return spin_lock_blocking(lock); }
void __not_in_flash_func(pt_unlock)(uint32_t saved) { spin_unlock(lock, saved); }

// ---------------------------------------------------------------------
// Core 1
// ---------------------------------------------------------------------
uint32_t plat_ms(void) { return to_ms_since_boot(get_absolute_time()); }

// The PC's address: the flash at 1 MB ("PTS1" + text); next to PicoAmp (PICOTUBE_DUAL)
// 1 MB after PicoTube's own start, at 9 MB
#ifndef PT_FLASH_BASE
#define PT_FLASH_BASE 0u
#endif
#define SET_OFFSET  (PT_FLASH_BASE + 0x100000u)

// Back to PicoAmp (PICOTUBE_DUAL): an ordinary restart starts PicoAmp's firmware
void plat_to_picoamp(uint32_t delay_ms)
{
#ifdef PICOTUBE_DUAL
    watchdog_hw->scratch[1] = 0;
    watchdog_hw->scratch[0] = 0;
    watchdog_reboot(0, 0, delay_ms ? delay_ms : 1);
#else
    (void)delay_ms;
#endif
}

void plat_load_pc(char *out, int size)
{
    const uint8_t *p = (const uint8_t *)(XIP_BASE + SET_OFFSET);
    int n = 0;
    if (!memcmp(p, "PTS1", 4))
        while (n < size - 1 && p[4 + n] && p[4 + n] != 0xFF) { out[n] = (char)p[4 + n]; n++; }
    out[n] = 0;
}

static void __no_inline_not_in_flash_func(flash_write)(const uint8_t *page)
{
    uint32_t s = save_and_disable_interrupts();
    flash_range_erase(SET_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(SET_OFFSET, page, FLASH_PAGE_SIZE);
    qmi_hw->m[0].timing = 0x40000202;           // (as at the start)
    restore_interrupts(s);
}

void plat_save_pc(const char *pc)
{
    // core 0 runs from RAM only, so the flash can be written meanwhile
    static uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    memcpy(page, "PTS1", 4);
    size_t n = strlen(pc);
    if (n > 200) n = 200;
    memcpy(page + 4, pc, n);
    page[4 + n] = 0;
    flash_write(page);
}

// ---- the ESP-01 (WiFi): UART1 on GPIO 38 (TX) / 39 (RX), as the PicoVerse
// firmware has it, at the UNAPI ESP8266 firmware's 859372 baud (from PicoSing)
#define ESP_UART      uart1
#define ESP_TX_PIN    38
#define ESP_RX_PIN    39
#define ESP_BAUD      859372u
#define ESP_RX_SIZE   4096u
static uint8_t esp_rx[ESP_RX_SIZE];
static volatile uint32_t esp_head, esp_tail;
static bool esp_ready;

static void __not_in_flash_func(esp_rx_irq)(void)
{
    while (uart_is_readable(ESP_UART))
    {
        uint8_t b = (uint8_t)uart_getc(ESP_UART);
        uint32_t h = esp_head, n = (h + 1u) % ESP_RX_SIZE;
        if (n == esp_tail) continue;              // full: lost
        esp_rx[h] = b;
        __dmb();
        esp_head = n;
    }
}

uint32_t nethal_millis(void) { return plat_ms(); }
bool nethal_present(void) { return true; }

bool uart_hal_open(void)
{
    if (!esp_ready)
    {
        uart_init(ESP_UART, ESP_BAUD);
        gpio_set_function(ESP_TX_PIN, GPIO_FUNC_UART_AUX);
        gpio_set_function(ESP_RX_PIN, GPIO_FUNC_UART_AUX);
        uart_set_format(ESP_UART, 8, 1, UART_PARITY_NONE);
        uart_set_hw_flow(ESP_UART, false, false);
        uart_set_fifo_enabled(ESP_UART, true);
        while (uart_is_readable(ESP_UART)) (void)uart_getc(ESP_UART);
        irq_set_exclusive_handler(UART1_IRQ, esp_rx_irq);
        irq_set_enabled(UART1_IRQ, true);
        uart_set_irq_enables(ESP_UART, true, false);
        esp_ready = true;
    }
    esp_tail = esp_head;
    return true;
}

void uart_hal_close(void) { }

size_t uart_hal_write(const uint8_t *p, size_t n)
{
    size_t done = 0;
    while (done < n && uart_is_writable(ESP_UART)) uart_putc_raw(ESP_UART, (char)p[done++]);
    return done;
}

size_t uart_hal_read(uint8_t *p, size_t n)
{
    size_t done = 0;
    uint32_t t = esp_tail, h = esp_head;
    __dmb();
    while (done < n && t != h) { p[done++] = esp_rx[t]; t = (t + 1u) % ESP_RX_SIZE; }
    __dmb();
    esp_tail = t;
    return done;
}

static void core1_main(void)
{
    app_init();
    while (true)
    {
        app_poll(plat_ms());
        if (app_idle()) busy_wait_us_32(50);    // (core 0 serves the bus with its interrupts off: no alarm, no WFE)
    }
}

static uint32_t core1_stack[16 * 1024 / 4];

// ---------------------------------------------------------------------
// Core 0: MSX bus (after loadrom.c by Cristiano Goncalves)
// ---------------------------------------------------------------------
static PIO bus_pio;
static uint sm_read, sm_write;

static void setup_gpio(void)
{
    for (uint pin = PIN_A0; pin <= PIN_A15; ++pin)
    {
        gpio_init(pin);
        gpio_set_input_hysteresis_enabled(pin, true);
        gpio_set_dir(pin, GPIO_IN);
    }
    for (uint pin = PIN_D0; pin <= PIN_D7; ++pin)
    {
        gpio_init(pin);
        gpio_set_input_hysteresis_enabled(pin, true);
    }
    gpio_init(PIN_RD);      gpio_set_dir(PIN_RD, GPIO_IN);
    gpio_init(PIN_WR);      gpio_set_dir(PIN_WR, GPIO_IN);
    gpio_init(PIN_IORQ);    gpio_set_dir(PIN_IORQ, GPIO_IN);
    gpio_init(PIN_SLTSL);   gpio_set_dir(PIN_SLTSL, GPIO_IN);
    gpio_init(PIN_BUSSDIR); gpio_set_dir(PIN_BUSSDIR, GPIO_IN);
}

static void bus_init(void)
{
    bus_pio = pio0;
    sm_read = 0;
    sm_write = 1;
    pio_sm_claim(bus_pio, sm_read);
    pio_sm_claim(bus_pio, sm_write);
    uint off_read  = pio_add_program(bus_pio, &msx_read_responder_program);
    uint off_write = pio_add_program(bus_pio, &msx_write_captor_program);

    pio_sm_config cr = msx_read_responder_program_get_default_config(off_read);
    sm_config_set_in_pins(&cr, PIN_A0);
    sm_config_set_in_shift(&cr, false, false, 16);
    sm_config_set_out_pins(&cr, PIN_D0, 8);
    sm_config_set_out_shift(&cr, true, false, 32);
    sm_config_set_sideset_pins(&cr, PIN_WAIT);
    sm_config_set_jmp_pin(&cr, PIN_RD);
    sm_config_set_clkdiv(&cr, 1.0f);
    pio_sm_init(bus_pio, sm_read, off_read, &cr);

    pio_sm_config cw = msx_write_captor_program_get_default_config(off_write);
    sm_config_set_in_pins(&cw, PIN_A0);
    sm_config_set_in_shift(&cw, false, false, 32);
    sm_config_set_fifo_join(&cw, PIO_FIFO_JOIN_RX);
    sm_config_set_jmp_pin(&cw, PIN_WR);
    sm_config_set_clkdiv(&cw, 1.0f);
    pio_sm_init(bus_pio, sm_write, off_write, &cw);

    pio_gpio_init(bus_pio, PIN_WAIT);
    pio_sm_set_consecutive_pindirs(bus_pio, sm_read, PIN_WAIT, 1, true);
    for (uint pin = PIN_D0; pin <= PIN_D7; ++pin) pio_gpio_init(bus_pio, pin);
    pio_sm_set_consecutive_pindirs(bus_pio, sm_read, PIN_D0, 8, false);
    pio_sm_set_consecutive_pindirs(bus_pio, sm_write, PIN_D0, 8, false);
    gpio_put(PIN_WAIT, 1);

    pio_sm_set_enabled(bus_pio, sm_read, true);
    pio_sm_set_enabled(bus_pio, sm_write, true);
}

static inline void __not_in_flash_func(drain_writes)(void)
{
    while (!pio_sm_is_rx_fifo_empty(bus_pio, sm_write))
    {
        uint32_t s = pio_sm_get(bus_pio, sm_write);
        pt_write((uint16_t)(s & 0xFFFFu), (uint8_t)(s >> 16));
    }
}

static void __no_inline_not_in_flash_func(bus_loop)(void)
{
    while (true)
    {
        uint16_t addr;
        while (true)
        {
            drain_writes();
            if (!pio_sm_is_rx_fifo_empty(bus_pio, sm_read))
            {
                addr = (uint16_t)pio_sm_get(bus_pio, sm_read);
                break;
            }
        }
        // a write just before this read (a bank, "take") goes first
        drain_writes();

        uint32_t out = 0xFFu;               // not driven
        if (addr >= 0x4000u && addr <= 0xBFFFu) out = (uint32_t)pt_read(addr) | 0xFF00u;
        pio_sm_put_blocking(bus_pio, sm_read, out);
    }
}

int main(void)
{
    // Same flash timing and clock as the PicoVerse loadrom firmware
    qmi_hw->m[0].timing = 0x40000202;
    set_sys_clock_khz(210000, true);

    setup_gpio();
    lock = spin_lock_instance((uint)spin_lock_claim_unused(true));
    pt_init(msx_rom);

    // The bus first: the MSX may already look for the ROM
    bus_init();
    multicore_launch_core1_with_stack(core1_main, core1_stack, sizeof core1_stack);
    bus_loop();
    return 0;
}
