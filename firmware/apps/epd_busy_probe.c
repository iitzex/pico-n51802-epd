#include <stdint.h>
#include "nrf.h"
#include "epd_uc8176.h"

/* BUSY / 0x71 experiment for WFT0420CZ15 (4.2" 400x300 BWR, UC8176/UC8276C).
 *
 * Background: the reference firmware for this exact tag (uarix/nRF51-EPD,
 * Waveshare EPD_4in2b_V2 driver) never just watches the BUSY line. Its
 * ReadBusy() sends 0x71 GET STATUS, waits 50 ms, then checks BUSY, and loops
 * until BUSY reads high. Our own measurements so far only watched the BUSY
 * line passively and saw no pulse at all during a real 20 s refresh, so the
 * working firmware uses a fixed 20 s delay instead.
 *
 * This program asks a narrower question: does BUSY toggle during DRF when
 * 0x71 keeps being polled? It performs one real refresh (black screen) and
 * samples the pair (BUSY level, 0x71 status) every 100 ms for 25.6 s while
 * still honouring the fixed 20 s wait at the end, so a wrong answer cannot
 * corrupt the image that stays on the panel.
 *
 * epd_diag layout:
 *   [0]  magic 0x45504437 ("EPD7")
 *   [1]  stage: 1 = power on done, 2 = planes written, 3 = sampling done
 *   [2]  number of 0x71 polls
 *   [3]  polls where BUSY was low right after 0x71
 *   [4]  status at the first sample
 *   [5]  status at the last sample
 *   [6]  BUSY level at the last sample
 *   [7]  BUSY level before the first poll (untouched line)
 *   [8]  first sample time (ms) with BUSY low after 0x71, 0xFFFFFFFF = never
 *   [9]  how long BUSY stayed low, ms (0 = never seen)
 *   [10..27] transition log, 9 entries of (ms, status<<8 | busy_level_before_poll)
 *   [28] total sampling window, ms
 *   [29] GPIO->IN at the end
 *   [30] GPIO->DIR at the end
 */

#define EPD_WIDTH   400
#define EPD_HEIGHT  300

#define SAMPLE_STEP_MS  100
#define SAMPLES         256        /* 25.6 s */

#define LOG_ENTRIES     9

volatile uint32_t epd_diag[32] __attribute__((used));

static void fill_plane(uint8_t cmd, uint8_t value)
{
    int n = (EPD_WIDTH / 8) * EPD_HEIGHT;

    epd_cmd(cmd);
    while (n--)
    {
        epd_dat(value);
    }
}

int main(void)
{
    uint32_t i;
    uint32_t prev_busy;
    uint32_t prev_status;
    uint32_t polls = 0;
    uint32_t busy_low_polls = 0;
    uint32_t low_first = 0xFFFFFFFFUL;
    uint32_t low_last = 0xFFFFFFFFUL;
    uint32_t log_used = 0;
    uint32_t t0;

    epd_timer_init();
    epd_gpio_init();

    for (i = 0; i < 32; i++)
    {
        epd_diag[i] = 0;
    }
    epd_diag[0] = 0x45504437UL;   /* "EPD7" */
    epd_diag[8] = 0xFFFFFFFFUL;

    /* --- one real refresh cycle, black screen --- */
    epd_reset();
    epd_diag[7] = epd_pin_level(EPD_PIN_BUSY);

    epd_cmd(0x04);                        /* power on */
    epd_delay_ms(1000);

    epd_cmd(0x00);                        /* panel setting: exactly two bytes */
    epd_dat(0x0F);
    epd_dat(0x0D);

    fill_plane(0x10, 0x00);               /* black plane: 0 = black */
    fill_plane(0x13, 0xFF);               /* red plane, wire format: 1 = not red */
    epd_diag[1] = 2;

    /* --- refresh, then poll 0x71 while sampling BUSY --- */
    t0 = epd_now();
    epd_cmd(0x12);

    prev_busy = epd_pin_level(EPD_PIN_BUSY);
    prev_status = 0;

    for (i = 0; i < SAMPLES; i++)
    {
        uint32_t now_ms = (epd_now() - t0) / 1000UL;
        uint32_t before = epd_pin_level(EPD_PIN_BUSY);
        uint32_t status = epd_read_status();      /* this sends 0x71 */
        uint32_t after = epd_pin_level(EPD_PIN_BUSY);

        polls++;
        if (after == 0)
        {
            busy_low_polls++;
            if (low_first == 0xFFFFFFFFUL)
            {
                low_first = now_ms;
                epd_diag[8] = low_first;
            }
            low_last = now_ms;
        }

        if (i == 0)
        {
            epd_diag[4] = status;
        }

        /* Log every change of (BUSY before poll, status, BUSY after poll). */
        if (status != prev_status || before != prev_busy)
        {
            if (log_used < LOG_ENTRIES)
            {
                epd_diag[10 + log_used * 2]     = now_ms;
                epd_diag[10 + log_used * 2 + 1] = (status << 8) | before;
                log_used++;
            }
            prev_status = status;
            prev_busy = before;
        }

        epd_diag[6] = after;
        epd_diag[5] = status;

        epd_delay_ms(SAMPLE_STEP_MS);
    }

    epd_diag[2] = polls;
    epd_diag[3] = busy_low_polls;
    if (low_first != 0xFFFFFFFFUL)
    {
        epd_diag[9] = low_last - low_first + SAMPLE_STEP_MS;
    }
    epd_diag[28] = (epd_now() - t0) / 1000UL;

    /* Honour the known-good fixed wait so the panel is left in a sane state. */
    while ((epd_now() - t0) < 20000000UL)
    {
        /* spin */
    }

    epd_cmd(0x50);
    epd_dat(0xF7);
    epd_delay_ms(100);
    epd_cmd(0x02);
    epd_delay_ms(300);
    epd_cmd(0x07);
    epd_dat(0xA5);
    epd_delay_ms(300);
    epd_all_idle();

    epd_diag[29] = NRF_GPIO->IN;
    epd_diag[30] = NRF_GPIO->DIR;
    epd_diag[1] = 3;

    while (1)
    {
        __WFI();
    }
}
