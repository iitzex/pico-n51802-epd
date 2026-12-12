#include <stdint.h>
#include "nrf.h"
#include "epd_uc8176.h"

/* Three full-screen fills on WFT0420CZ15 (4.2" 400x300 BWR), UC8176:
 *
 *   black screen -> 10 s -> red screen -> 10 s -> white screen
 *
 * Each screen is a complete stock-firmware cycle, because the controller is
 * put into deep sleep at the end of every refresh:
 *
 *   reset (3 pulses) -> 0x04 PON -> 0x00 {0x0F,0x0D}
 *   -> 0x10 + 15000 bytes (black plane, 1 = not black)
 *   -> 0x13 + 15000 bytes (red plane, sent inverted: 0 = red)
 *   -> 0x12 refresh -> poll 0x71/BUSY until the waveform ends (~15.4 s)
 *   -> 0x50 = 0xF7 -> 0x02 POF -> 0x07 = 0xA5 deep sleep
 *
 * Plane bytes per screen:
 *
 *   screen   black plane   red plane (wire)
 *   black    0x00          0xFF
 *   red      0xFF          0x00
 *   white    0xFF          0xFF
 *
 * After the third screen the panel stays white and the firmware idles with no
 * LED activity. Results land in epd_diag[] for SWD readback.
 *
 * epd_diag layout:
 *   [0]  magic 0x45504436
 *   [1]  stage reached (1..4, 4 = all three screens done)
 *   [2]  screens completed
 *   [3]  total time from start, ms
 *   [4]  cycle 1 (black) duration, ms
 *   [5]  cycle 2 (red) duration, ms
 *   [6]  cycle 3 (white) duration, ms
 *   [7]  refresh wait from 0x12 to BUSY release, first screen, ms
 *   [8]  refresh wait, last screen, ms
 *   [9]  0x71 status after the first PON (best effort)
 *   [10] GPIO->IN at the end
 *   [11] GPIO->DIR at the end
 *   [12] refreshes where BUSY never asserted (fell back to the fixed 20 s)
 */

#define EPD_WIDTH   400
#define EPD_HEIGHT  300
#define SCREENS     3

volatile uint32_t epd_diag[16] __attribute__((used));

static const uint8_t fill_bw[SCREENS]  = {0x00, 0xFF, 0xFF};  /* black, red, white */
static const uint8_t fill_red[SCREENS] = {0xFF, 0x00, 0xFF};  /* red plane, wire format */

/* Watch BUSY for one pulse away from its idle level. Returns pulse width in
 * us, 0 if no complete pulse was seen within max_us. */
static uint32_t watch_busy_pulse_us(uint32_t max_us)
{
    uint32_t t0 = epd_now();
    uint32_t idle = epd_pin_level(EPD_PIN_BUSY);
    uint32_t saw = 0;
    uint32_t start = 0;
    uint32_t len = 0;

    while ((epd_now() - t0) < max_us)
    {
        uint32_t lvl = epd_pin_level(EPD_PIN_BUSY);

        if (!saw && lvl != idle)
        {
            saw = 1;
            start = epd_now();
        }
        else if (saw && lvl == idle)
        {
            len = epd_now() - start;
            break;
        }
        epd_delay_us(200);
    }

    return len;
}

static void fill_plane(uint8_t cmd, uint8_t value)
{
    int n = (EPD_WIDTH / 8) * EPD_HEIGHT;

    epd_cmd(cmd);
    while (n--)
    {
        epd_dat(value);
    }
}

/* One full stock-firmware refresh cycle. Returns its duration in ms. */
static uint32_t show_screen(uint8_t bw_value, uint8_t red_value, int first, int last)
{
    uint32_t t0 = epd_now();
    uint32_t t_mark;
    uint32_t elapsed;
    uint32_t wait;
    uint32_t fallback;

    epd_reset();

    epd_cmd(0x04);                       /* power on */
    t_mark = epd_now();
    (void)watch_busy_pulse_us(1200000UL);
    elapsed = epd_now() - t_mark;
    if (elapsed < 1000000UL)
    {
        epd_delay_us(1000000UL - elapsed);   /* power-on ramp ~1 s */
    }

    epd_cmd(0x00);                       /* panel setting */
    epd_dat(0x0F);
    epd_dat(0x0D);

    if (first)
    {
        epd_diag[9] = epd_read_status();
    }

    fill_plane(0x10, bw_value);
    fill_plane(0x13, red_value);

    t_mark = epd_now();
    epd_cmd(0x12);                       /* display refresh */
    wait = epd_wait_refresh(&fallback);
    if (fallback)
    {
        epd_diag[12]++;                  /* BUSY silent: keep the old fixed wait */
        elapsed = epd_now() - t_mark;
        if (elapsed < 20000000UL)
        {
            epd_delay_us(20000000UL - elapsed);
        }
    }
    else if (first)
    {
        epd_diag[7] = wait / 1000UL;
    }
    else if (last)
    {
        epd_diag[8] = wait / 1000UL;
    }

    epd_cmd(0x50);                       /* VCOM / data interval */
    epd_dat(0xF7);
    epd_delay_ms(100);
    epd_cmd(0x02);                       /* power off */
    epd_delay_ms(300);
    epd_cmd(0x07);                       /* deep sleep */
    epd_dat(0xA5);
    epd_delay_ms(300);
    epd_all_idle();

    return (epd_now() - t0) / 1000UL;
}

int main(void)
{
    uint32_t t0;
    int i;

    epd_timer_init();
    epd_gpio_init();

    epd_diag[0] = 0x45504436UL;  /* "EPD6" */
    epd_diag[11] = NRF_GPIO->DIR;

    t0 = epd_now();
    epd_diag[1] = 1;

    for (i = 0; i < SCREENS; i++)
    {
        uint32_t ms;

        ms = show_screen(fill_bw[i], fill_red[i], i == 0, i == (SCREENS - 1));
        epd_diag[4 + i] = ms;
        epd_diag[2] = (uint32_t)(i + 1);

        if (i != (SCREENS - 1))
        {
            epd_diag[1] = (uint32_t)(i + 2);
            epd_delay_ms(10000);         /* 10 s between screens */
        }
    }

    epd_diag[3] = (epd_now() - t0) / 1000UL;
    epd_diag[10] = NRF_GPIO->IN;
    epd_diag[11] = NRF_GPIO->DIR;
    epd_diag[1] = 4;

    /* done: no LED activity, just idle until the next reset */
    while (1)
    {
        __WFI();
    }
}
