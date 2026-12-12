#include <stdint.h>
#include "nrf.h"
#include "nrf_gpio.h"

/* EPD liveness probe v2 for WFT0420CZ15 (4.2" 400x300 BWR, UC8276C).
 *
 * Wiring (nRF51802 QFN48):
 *   P0.10 (pin 16) -> MOSI (SDI)   FPC pin 14
 *   P0.11 (pin 17) -> SCLK         FPC pin 13
 *   P0.12 (pin 18) -> CS           FPC pin 12
 *   P0.13 (pin 19) -> DC           FPC pin 11
 *   P0.14 (pin 20) -> RST          FPC pin 10
 *   P0.15 (pin 21) -> BUSY         FPC pin 9
 *   P0.16 (pin 22) -> BS (low = 4-wire SPI)  FPC pin 8
 *   P0.09 (pin 15) -> coil wakeup (only observed, never driven)
 *
 * v2 adds line-continuity tests: a pin that the controller really drives
 * reads the same with an internal pull-up and pull-down. A floating line
 * follows the pull (1 with pull-up, 0 with pull-down).
 *
 * No refresh is performed (no waveform / LUT writes). Results land in
 * epd_diag[] and are read back over SWD.
 *
 * epd_diag layout:
 *   [0]  magic 0x45504432
 *   [1]  pass counter
 *   [2]  BUSY, no pull
 *   [3]  BUSY, pull-up
 *   [4]  BUSY, pull-down
 *   [5]  coil, no pull
 *   [6]  coil, pull-up
 *   [7]  coil, pull-down
 *   [8]  BUSY 10 ms after reset pulse, no pull
 *   [9]  BUSY samples after reset, word 0 (first 32 samples)
 *   [10] BUSY samples after reset, word 1 (next 32 samples)
 *   [11] status (0x71) before PON, read 1
 *   [12] status before PON, read 2
 *   [13] status before PON, read 3
 *   [14] BUSY samples after PON, word 0
 *   [15] BUSY samples after PON, word 1
 *   [16] BUSY samples after PON, word 2
 *   [17] BUSY samples after PON, word 3
 *   [18] BUSY level at end of the PON window
 *   [19] status (0x71) after PON, read 1
 *   [20] status after PON, read 2
 *   [21] result code: 0 = idle, 1 = no edge after PON, 2 = busy pulse
 *   [22] GPIO->IN snapshot before reset
 *   [23] DIR register after configuration
 */

#define PIN_COIL 9
#define PIN_MOSI 10
#define PIN_SCLK 11
#define PIN_CS   12
#define PIN_DC   13
#define PIN_RST  14
#define PIN_BUSY 15
#define PIN_BS   16

#define B(x) (1UL << (x))

#define CMD_PANEL_SETTING 0x00
#define CMD_POWER_SETTING 0x01
#define CMD_POWER_OFF     0x02
#define CMD_POWER_ON      0x04
#define CMD_BOOSTER       0x06
#define CMD_GET_STATUS    0x71

#define SAMPLE_STEP_US 5000UL     /* 5 ms per sample after reset */
#define SAMPLE_STEP_PON 20000UL   /* 20 ms per sample after PON */

volatile uint32_t epd_diag[24] __attribute__((used));

static void timer_init_1mhz(void)
{
    NRF_TIMER0->TASKS_STOP  = 1;
    NRF_TIMER0->TASKS_CLEAR = 1;
    NRF_TIMER0->MODE        = TIMER_MODE_MODE_Timer;
    NRF_TIMER0->BITMODE     = TIMER_BITMODE_BITMODE_32Bit;
    NRF_TIMER0->PRESCALER   = 4;      /* 16 MHz / 2^4 = 1 MHz */
    NRF_TIMER0->TASKS_START = 1;
}

/* nRF51 TIMER has no readable COUNTER register; capture into CC[1] instead. */
static uint32_t timer_now(void)
{
    NRF_TIMER0->TASKS_CAPTURE[1] = 1;
    return NRF_TIMER0->CC[1];
}

static void delay_us(uint32_t us)
{
    uint32_t t0 = timer_now();

    while ((timer_now() - t0) < us)
    {
        /* busy wait */
    }
}

static uint32_t bus_y_level(void)
{
    return (NRF_GPIO->IN & B(PIN_BUSY)) ? 1UL : 0UL;
}

static uint32_t pin_level(uint32_t pin)
{
    return (NRF_GPIO->IN & B(pin)) ? 1UL : 0UL;
}

static void spi_byte(uint8_t b)
{
    uint32_t i;

    for (i = 0; i < 8; i++)
    {
        if (b & 0x80U)
        {
            NRF_GPIO->OUTSET = B(PIN_MOSI);
        }
        else
        {
            NRF_GPIO->OUTCLR = B(PIN_MOSI);
        }
        __NOP();
        __NOP();
        NRF_GPIO->OUTSET = B(PIN_SCLK);
        __NOP();
        __NOP();
        NRF_GPIO->OUTCLR = B(PIN_SCLK);
        __NOP();
        __NOP();
        b = (uint8_t)(b << 1);
    }
}

static void epd_cmd(uint8_t cmd)
{
    NRF_GPIO->OUTCLR = B(PIN_DC) | B(PIN_CS);
    spi_byte(cmd);
    NRF_GPIO->OUTSET = B(PIN_DC);
}

static void epd_data(uint8_t data)
{
    spi_byte(data);
}

static void epd_end(void)
{
    NRF_GPIO->OUTSET = B(PIN_CS);
}

static uint8_t epd_read_status(void)
{
    uint8_t value = 0;
    uint32_t i;

    NRF_GPIO->OUTCLR = B(PIN_DC) | B(PIN_CS);
    spi_byte(CMD_GET_STATUS);
    NRF_GPIO->OUTSET = B(PIN_DC);

    nrf_gpio_cfg_input(PIN_MOSI, NRF_GPIO_PIN_NOPULL);
    delay_us(1);

    for (i = 0; i < 8; i++)
    {
        uint32_t bit;

        __NOP();
        bit = pin_level(PIN_MOSI);
        value = (uint8_t)((value << 1) | bit);
        NRF_GPIO->OUTSET = B(PIN_SCLK);
        __NOP();
        __NOP();
        NRF_GPIO->OUTCLR = B(PIN_SCLK);
        __NOP();
        __NOP();
    }

    nrf_gpio_cfg_output(PIN_MOSI);
    NRF_GPIO->OUTSET = B(PIN_CS);

    return value;
}

/* Sample a pin into a 32 bit word, MSB = first sample. */
static uint32_t sample_word(uint32_t pin, uint32_t step_us)
{
    uint32_t word = 0;
    uint32_t i;

    for (i = 0; i < 32; i++)
    {
        word = (word << 1) | pin_level(pin);
        delay_us(step_us);
    }

    return word;
}

static void gpio_init(void)
{
    nrf_gpio_cfg_output(PIN_MOSI);
    nrf_gpio_cfg_output(PIN_SCLK);
    nrf_gpio_cfg_output(PIN_CS);
    nrf_gpio_cfg_output(PIN_DC);
    nrf_gpio_cfg_output(PIN_RST);
    nrf_gpio_cfg_output(PIN_BS);
    nrf_gpio_cfg_input(PIN_BUSY, NRF_GPIO_PIN_NOPULL);
    nrf_gpio_cfg_input(PIN_COIL, NRF_GPIO_PIN_NOPULL);

    NRF_GPIO->OUTCLR = B(PIN_SCLK) | B(PIN_CS) | B(PIN_DC) | B(PIN_BS);
    NRF_GPIO->OUTSET = B(PIN_RST);
    delay_us(10);

    epd_diag[23] = NRF_GPIO->DIR;
}

static void epd_reset(void)
{
    NRF_GPIO->OUTCLR = B(PIN_RST);
    delay_us(20000);
    NRF_GPIO->OUTSET = B(PIN_RST);
    delay_us(20000);
}

int main(void)
{
    uint32_t pass = 0;

    timer_init_1mhz();
    gpio_init();

    epd_diag[0] = 0x45504432UL;  /* "EPD2" */

    while (1)
    {
        uint32_t i;

        pass++;
        epd_diag[1] = pass;
        for (i = 2; i <= 22; i++)
        {
            epd_diag[i] = 0;
        }

        /* Line continuity: does the controller drive BUSY / coil? */
        nrf_gpio_cfg_input(PIN_BUSY, NRF_GPIO_PIN_NOPULL);
        nrf_gpio_cfg_input(PIN_COIL, NRF_GPIO_PIN_NOPULL);
        delay_us(1000);
        epd_diag[2] = bus_y_level();
        epd_diag[5] = pin_level(PIN_COIL);

        nrf_gpio_cfg_input(PIN_BUSY, NRF_GPIO_PIN_PULLUP);
        nrf_gpio_cfg_input(PIN_COIL, NRF_GPIO_PIN_PULLUP);
        delay_us(1000);
        epd_diag[3] = bus_y_level();
        epd_diag[6] = pin_level(PIN_COIL);

        nrf_gpio_cfg_input(PIN_BUSY, NRF_GPIO_PIN_PULLDOWN);
        nrf_gpio_cfg_input(PIN_COIL, NRF_GPIO_PIN_PULLDOWN);
        delay_us(1000);
        epd_diag[4] = bus_y_level();
        epd_diag[7] = pin_level(PIN_COIL);

        nrf_gpio_cfg_input(PIN_BUSY, NRF_GPIO_PIN_NOPULL);
        nrf_gpio_cfg_input(PIN_COIL, NRF_GPIO_PIN_NOPULL);

        epd_diag[22] = NRF_GPIO->IN;

        epd_reset();
        delay_us(10000);
        epd_diag[8] = bus_y_level();
        epd_diag[9]  = sample_word(PIN_BUSY, SAMPLE_STEP_US);
        epd_diag[10] = sample_word(PIN_BUSY, SAMPLE_STEP_US);

        /* Panel setting: LUT from OTP, 4.2" 400x300 BWR defaults. */
        epd_cmd(CMD_PANEL_SETTING);
        epd_data(0x3F);
        epd_end();

        epd_cmd(CMD_POWER_SETTING);
        epd_data(0x03);
        epd_data(0x00);
        epd_data(0x2B);
        epd_data(0x2B);
        epd_data(0x13);
        epd_end();

        epd_cmd(CMD_BOOSTER);
        epd_data(0x17);
        epd_data(0x17);
        epd_data(0x17);
        epd_end();

        epd_diag[11] = epd_read_status();
        epd_diag[12] = epd_read_status();
        epd_diag[13] = epd_read_status();

        epd_cmd(CMD_POWER_ON);
        epd_end();

        /* 128 samples x 20 ms = 2.56 s of BUSY history. */
        epd_diag[14] = sample_word(PIN_BUSY, SAMPLE_STEP_PON);
        epd_diag[15] = sample_word(PIN_BUSY, SAMPLE_STEP_PON);
        epd_diag[16] = sample_word(PIN_BUSY, SAMPLE_STEP_PON);
        epd_diag[17] = sample_word(PIN_BUSY, SAMPLE_STEP_PON);
        epd_diag[18] = bus_y_level();

        epd_diag[19] = epd_read_status();
        epd_diag[20] = epd_read_status();

        epd_diag[21] = (epd_diag[14] | epd_diag[15] | epd_diag[16] | epd_diag[17])
                       ? 1UL : 0UL;

        epd_cmd(CMD_POWER_OFF);
        epd_end();

        delay_us(1000000);
    }
}
