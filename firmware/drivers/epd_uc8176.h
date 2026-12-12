#ifndef EPD_UC8176_H
#define EPD_UC8176_H

/* Low-level helpers for the WFT0420CZ15 (4.2" 400x300 BWR) panel on an
 * nRF51802 (QFN48). Command framing and reset follow the sequence recovered
 * from the stock firmware of this exact board (bearice/eink-n51802,
 * src/panel_wft0420.c / src/epd_bus.c):
 *
 *   P0.10 (pin 16) -> MOSI (SDI)   FPC pin 14
 *   P0.11 (pin 17) -> SCLK         FPC pin 13
 *   P0.12 (pin 18) -> CS           FPC pin 12
 *   P0.13 (pin 19) -> DC           FPC pin 11
 *   P0.14 (pin 20) -> RST          FPC pin 10
 *   P0.15 (pin 21) -> BUSY         FPC pin 9  (not reliable on this panel)
 *   P0.16 (pin 22) -> BS1          FPC pin 8  (low while talking = 4-wire SPI)
 *   P0.09 (pin 15) -> coil wakeup (never driven here)
 *
 * Framing: every command and every data byte gets its own CS pulse, exactly
 * like the stock firmware (DC low for command, DC high for data).
 */

#include <stdint.h>
#include "nrf.h"
#include "nrf_gpio.h"

#define EPD_PIN_COIL 9
#define EPD_PIN_MOSI 10
#define EPD_PIN_SCLK 11
#define EPD_PIN_CS   12
#define EPD_PIN_DC   13
#define EPD_PIN_RST  14
#define EPD_PIN_BUSY 15
#define EPD_PIN_BS   16

#define EPD_B(x) (1UL << (x))

/* Time base: RTC1.
 *
 * TIMER0 is owned by the SoftDevice once it is enabled, and on the
 * nRF51x22 (this chip) TIMER1/TIMER2 are only 8/16-bit, so they cannot
 * measure the 15-20 s refresh waveform. RTC1 is a free 24-bit counter at
 * 32768 Hz (wraps every ~512 s) that S130 does not use, so use it for both
 * the microsecond delays and the refresh timing.
 *
 * epd_timer_init() starts the LFCLK (RC oscillator; this board has no
 * 32.768 kHz crystal) so the bare-metal apps work too. When the SoftDevice
 * is enabled it restarts LFCLK with the configured source, which pauses the
 * counter for a moment at boot only.
 */
#define EPD_RTC NRF_RTC1

static inline void epd_timer_init(void)
{
    NRF_CLOCK->EVENTS_LFCLKSTARTED = 0;
    NRF_CLOCK->TASKS_LFCLKSTART    = 1;
    while (NRF_CLOCK->EVENTS_LFCLKSTARTED == 0)
    {
        /* wait for the 32.768 kHz clock */
    }

    EPD_RTC->TASKS_STOP  = 1;
    EPD_RTC->TASKS_CLEAR = 1;
    EPD_RTC->PRESCALER   = 0;        /* 32768 Hz */
    EPD_RTC->TASKS_START = 1;
}

static inline uint32_t epd_ticks(void)
{
    return EPD_RTC->COUNTER;         /* 24 bit, 1 tick = 30.5 us */
}

/* Microseconds since boot, truncated to the 30.5 us RTC resolution.
 * 1 tick = 1/32768 s = 30.5176 us; 61/2 = 30.5 keeps the multiply in 32 bits
 * (COUNTER * 61 stays below 2^31 over the full 24-bit range). */
static inline uint32_t epd_now(void)
{
    return (epd_ticks() * 61UL) / 2UL;
}

static inline void epd_delay_us(uint32_t us)
{
    uint32_t t0 = epd_ticks();
    uint32_t ticks = (uint32_t)(((uint64_t)us * 32768ULL + 999999ULL) / 1000000ULL);

    /* Mask to 24 bits so a counter wrap in the middle of a delay does not
     * end it early (the longest delay here is ~20 s, far below the 512 s
     * wrap period). */
    while (((epd_ticks() - t0) & 0xFFFFFFUL) < ticks)
    {
        /* busy wait */
    }
}

static inline void epd_delay_ms(uint32_t ms)
{
    epd_delay_us(ms * 1000UL);
}

static inline uint32_t epd_pin_level(uint32_t pin)
{
    return (NRF_GPIO->IN & EPD_B(pin)) ? 1UL : 0UL;
}

static inline uint32_t epd_busy_low(void)
{
    return epd_pin_level(EPD_PIN_BUSY) == 0UL;
}

/* Mode 0, MSB first: data changes while CLK is low, then CLK rises. This is
 * the stock firmware's bit loop, with no inter-edge delays. */
static inline void epd_spi_byte(uint8_t b)
{
    int i;

    for (i = 7; i >= 0; i--)
    {
        NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_SCLK);
        if (b & (uint8_t)(1U << i))
        {
            NRF_GPIO->OUTSET = EPD_B(EPD_PIN_MOSI);
        }
        else
        {
            NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_MOSI);
        }
        NRF_GPIO->OUTSET = EPD_B(EPD_PIN_SCLK);
    }
}

/* Command byte: DC low, own CS pulse. */
static inline void epd_cmd(uint8_t cmd)
{
    NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_DC) | EPD_B(EPD_PIN_CS);
    epd_spi_byte(cmd);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_CS);
}

/* Data byte: DC high, own CS pulse. */
static inline void epd_dat(uint8_t data)
{
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_DC);
    NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_CS);
    epd_spi_byte(data);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_CS);
}

/* 0x71 GET STATUS. The controller drives SDA, so release MOSI while reading. */
static inline uint8_t epd_read_status(void)
{
    uint8_t value = 0;
    uint32_t i;

    NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_DC) | EPD_B(EPD_PIN_CS);
    epd_spi_byte(0x71);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_DC);

    nrf_gpio_cfg_input(EPD_PIN_MOSI, NRF_GPIO_PIN_NOPULL);
    epd_delay_us(1);

    for (i = 0; i < 8; i++)
    {
        uint32_t bit;

        __NOP();
        bit = epd_pin_level(EPD_PIN_MOSI);
        value = (uint8_t)((value << 1) | bit);
        NRF_GPIO->OUTSET = EPD_B(EPD_PIN_SCLK);
        __NOP();
        __NOP();
        NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_SCLK);
        __NOP();
        __NOP();
    }

    nrf_gpio_cfg_output(EPD_PIN_MOSI);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_CS);

    return value;
}

/* Wait for the 0x12 waveform to finish.
 *
 * The BUSY line only tracks progress while 0x71 GET STATUS keeps being sent:
 * polling it passively shows nothing, but with 0x71 in the loop BUSY asserts
 * within ~100 ms of 0x12 and releases after ~15.4 s (measured on this panel,
 * apps/epd_busy_probe.c). The same trick is what the reference firmware for
 * this tag (uarix/nRF51-EPD, Waveshare EPD_4in2b_V2) relies on.
 *
 * Phase A waits for BUSY to assert, phase B for it to release. If BUSY never
 * asserts the controller is not reporting progress, *fallback is set and the
 * caller must keep the conservative fixed delay instead of trusting this.
 *
 * Returns 0x12 -> release time in us, or 0 when nothing was measured.
 */
static inline uint32_t epd_wait_refresh(uint32_t *fallback)
{
    uint32_t t0 = epd_now();
    uint32_t seen_low = 0;

    *fallback = 0;
    epd_delay_ms(20);

    for (;;)
    {
        (void)epd_read_status();
        if (!epd_pin_level(EPD_PIN_BUSY))
        {
            seen_low = 1;
            break;
        }
        if ((epd_now() - t0) > 2000000UL)
        {
            break;
        }
        epd_delay_ms(20);
    }

    if (!seen_low)
    {
        *fallback = 1;
        return 0;
    }

    for (;;)
    {
        (void)epd_read_status();
        if (epd_pin_level(EPD_PIN_BUSY))
        {
            return epd_now() - t0;
        }
        if ((epd_now() - t0) > 25000000UL)
        {
            *fallback = 1;
            return 0;
        }
        epd_delay_ms(50);
    }
}

static inline void epd_gpio_init(void)
{
    nrf_gpio_cfg_output(EPD_PIN_MOSI);
    nrf_gpio_cfg_output(EPD_PIN_SCLK);
    nrf_gpio_cfg_output(EPD_PIN_CS);
    nrf_gpio_cfg_output(EPD_PIN_DC);
    nrf_gpio_cfg_output(EPD_PIN_RST);
    nrf_gpio_cfg_output(EPD_PIN_BS);
    nrf_gpio_cfg_input(EPD_PIN_BUSY, NRF_GPIO_PIN_NOPULL);
    nrf_gpio_cfg_input(EPD_PIN_COIL, NRF_GPIO_PIN_NOPULL);

    NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_SCLK) | EPD_B(EPD_PIN_CS) | EPD_B(EPD_PIN_DC);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_RST) | EPD_B(EPD_PIN_BS);
    epd_delay_us(10);
}

/* Stock reset: BS1 low, three RST low/high pulses of ~2 ms, ~180 ms settle. */
static inline void epd_reset(void)
{
    uint32_t i;

    NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_BS);

    for (i = 0; i < 3; i++)
    {
        NRF_GPIO->OUTCLR = EPD_B(EPD_PIN_RST);
        epd_delay_ms(2);
        NRF_GPIO->OUTSET = EPD_B(EPD_PIN_RST);
        epd_delay_ms(2);
    }

    epd_delay_ms(180);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_CS);
}

/* Idle line state the stock firmware leaves behind. */
static inline void epd_all_idle(void)
{
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_MOSI) | EPD_B(EPD_PIN_SCLK) |
                       EPD_B(EPD_PIN_CS) | EPD_B(EPD_PIN_DC) | EPD_B(EPD_PIN_RST);
    NRF_GPIO->OUTSET = EPD_B(EPD_PIN_BS);
}

#endif /* EPD_UC8176_H */
