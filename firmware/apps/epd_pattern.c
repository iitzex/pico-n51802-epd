#include <stdint.h>
#include "nrf.h"
#include "epd_uc8176.h"

/* Single-refresh image test for WFT0420CZ15 (4.2" 400x300 BWR).
 *
 * Uses the command sequence recovered from this board's stock firmware
 * (UC8176 "V1" batch):
 *
 *   reset (3 pulses) -> 0x04 PON -> 0x00 {0x0F,0x0D}
 *   -> 0x10 + 15000 bytes (black plane, 1 = not black)
 *   -> 0x13 + 15000 bytes (red plane, sent inverted: 0 = red)
 *   -> 0x12 refresh -> wait 20 s (fixed here; epd_fill_cycle already uses the
 *      faster epd_wait_refresh() 0x71/BUSY path, this image is pending a
 *      visual re-check before switching)
 *   -> 0x50 = 0xF7 -> 0x02 POF -> 0x07 = 0xA5 deep sleep
 *
 * Test image (white background):
 *   - black filled circle, top left
 *   - red filled square, middle
 *   - black / red / white horizontal stripes, bottom right
 *
 * The panel keeps the image without power, so this only runs once per reset.
 * Once done the firmware idles with no LED activity and epd_diag[] holds the
 * results.
 *
 * epd_diag layout:
 *   [0]  magic 0x45504435
 *   [1]  stage reached (1..6, 6 = image done)
 *   [2]  PON BUSY low pulse length in us (0 = none seen in 1.2 s)
 *   [3]  bytes sent to the black plane
 *   [4]  bytes sent to the red plane
 *   [5]  DRF BUSY low pulse length in us (0 = none seen in 2 s)
 *   [6]  total time from reset to deep sleep, ms
 *   [7]  GPIO->IN at the end
 *   [8]  GPIO->DIR at the end
 *   [9]  BUSY level at the end
 *   [10] 0x71 status right after PON (best effort)
 */

#define EPD_WIDTH   400
#define EPD_HEIGHT  300

#define COL_WHITE 0
#define COL_BLACK 1
#define COL_RED   2

/* This panel's scan direction is 180 deg from the way we address the RAM:
 * a pattern built for the top-left corner shows up bottom-right. Mirror both
 * axes when fetching pixels instead of touching the controller's settings. */
#define DISPLAY_ROTATED_180 1

volatile uint32_t epd_diag[16] __attribute__((used));

/* --- test pattern geometry --- */
#define CIRCLE_CX 85
#define CIRCLE_CY 85
#define CIRCLE_R  60

#define RED_X0 150
#define RED_X1 250
#define RED_Y0 100
#define RED_Y1 200

#define STRIPE_X0 250
#define STRIPE_X1 380
#define STRIPE_Y0 200
#define STRIPE_Y1 290
#define STRIPE_H  10

/* Intended layout, in the coordinate system the viewer sees. */
static int pattern_color(int x, int y)
{
    int dx = x - CIRCLE_CX;
    int dy = y - CIRCLE_CY;
    if ((dx * dx + dy * dy) <= (CIRCLE_R * CIRCLE_R))
    {
        return COL_BLACK;
    }

    if (x >= RED_X0 && x < RED_X1 && y >= RED_Y0 && y < RED_Y1)
    {
        return COL_RED;
    }

    if (x >= STRIPE_X0 && x < STRIPE_X1 && y >= STRIPE_Y0 && y < STRIPE_Y1)
    {
        int band = (y - STRIPE_Y0) / STRIPE_H;
        int mod = band % 3;

        if (mod == 0)
        {
            return COL_BLACK;
        }
        if (mod == 1)
        {
            return COL_RED;
        }
        return COL_WHITE;
    }

    return COL_WHITE;
}

/* Panel pixel (x, y) -> intended pattern pixel. */
static int color_at(int x, int y)
{
#if DISPLAY_ROTATED_180
    return pattern_color(EPD_WIDTH - 1 - x, EPD_HEIGHT - 1 - y);
#else
    return pattern_color(x, y);
#endif
}

/* Black plane: bit 1 = not black (white or red). */
static uint8_t bw_byte(int x, int y)
{
    uint8_t v = 0;
    int i;

    for (i = 0; i < 8; i++)
    {
        if (color_at(x + i, y) != COL_BLACK)
        {
            v = (uint8_t)(v | (0x80U >> i));
        }
    }

    return v;
}

/* Red plane, logical: bit 1 = red. The wire format is inverted on send. */
static uint8_t red_byte(int x, int y)
{
    uint8_t v = 0;
    int i;

    for (i = 0; i < 8; i++)
    {
        if (color_at(x + i, y) == COL_RED)
        {
            v = (uint8_t)(v | (0x80U >> i));
        }
    }

    return v;
}

static void send_plane(uint8_t cmd, uint8_t (*gen)(int, int), int invert,
                       uint32_t *count)
{
    int y;
    int x;

    epd_cmd(cmd);
    for (y = 0; y < EPD_HEIGHT; y++)
    {
        for (x = 0; x < EPD_WIDTH; x += 8)
        {
            uint8_t b = gen(x, y);

            epd_dat(invert ? (uint8_t)~b : b);
            (*count)++;
        }
    }
}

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

int main(void)
{
    uint32_t t0;
    uint32_t t_mark;
    uint32_t elapsed;
    uint32_t bw_bytes = 0;
    uint32_t red_bytes = 0;

    epd_timer_init();
    epd_gpio_init();

    epd_diag[0] = 0x45504435UL;  /* "EPD5" */
    epd_diag[8] = NRF_GPIO->DIR;

    t0 = epd_now();

    /* --- reset + power on --- */
    epd_diag[1] = 1;
    epd_reset();

    epd_cmd(0x04);                       /* power on */
    t_mark = epd_now();
    epd_diag[2] = watch_busy_pulse_us(1200000UL);
    elapsed = epd_now() - t_mark;
    if (elapsed < 1000000UL)
    {
        epd_delay_us(1000000UL - elapsed);   /* power-on ramp ~1 s */
    }

    epd_diag[1] = 2;
    epd_cmd(0x00);                       /* panel setting */
    epd_dat(0x0F);
    epd_dat(0x0D);

    epd_diag[10] = epd_read_status();

    /* --- image planes --- */
    epd_diag[1] = 3;
    send_plane(0x10, bw_byte, 0, &bw_bytes);
    epd_diag[3] = bw_bytes;

    epd_diag[1] = 4;
    send_plane(0x13, red_byte, 1, &red_bytes);
    epd_diag[4] = red_bytes;

    /* --- refresh: never trust BUSY, always give the waveform 20 s --- */
    epd_diag[1] = 5;
    t_mark = epd_now();
    epd_cmd(0x12);                       /* display refresh */
    epd_diag[5] = watch_busy_pulse_us(2000000UL);
    elapsed = epd_now() - t_mark;
    if (elapsed < 20000000UL)
    {
        epd_delay_us(20000000UL - elapsed);
    }

    /* --- power off + deep sleep (stock sequence) --- */
    epd_cmd(0x50);
    epd_dat(0xF7);
    epd_delay_ms(100);
    epd_cmd(0x02);
    epd_delay_ms(300);
    epd_cmd(0x07);
    epd_dat(0xA5);
    epd_delay_ms(300);
    epd_all_idle();

    epd_diag[6] = (epd_now() - t0) / 1000UL;
    epd_diag[7] = NRF_GPIO->IN;
    epd_diag[8] = NRF_GPIO->DIR;
    epd_diag[9] = epd_pin_level(EPD_PIN_BUSY);
    epd_diag[1] = 6;

    /* --- done: no LED activity, just idle until the next reset --- */
    while (1)
    {
        __WFI();
    }
}
