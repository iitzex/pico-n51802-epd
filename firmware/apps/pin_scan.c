#include <stdint.h>
#include "nrf.h"
#include "nrf_gpio.h"

/* Pin-scan firmware: walks LED_FIRST..LED_LAST one pin at a time. Each pin
 * blinks at 1 Hz (0.5 s on / 0.5 s off) for BLINK_HALF_PERIODS=20 (10 s),
 * then everything is off for GAP_HALF_PERIODS=10 (5 s) before the next pin.
 * After the last pin it wraps to LED_FIRST. Useful for finding which pins
 * have LEDs / test points on an unknown board.
 *
 * The board's three LEDs are P0.03 / P0.04 / P0.05 and are active low: drive
 * the pin to 0 to light the LED, 1 to turn it off. This matches
 * bearice/eink-n51802 (src/nrf51_min.h PIN_LED1..3 = 3/4/5, and
 * led_set(pin, on) writes on ? 0 : 1).
 *
 * When LED_FIRST == LED_LAST the firmware just blinks that single pin at
 * 1 Hz continuously (no 10 s / 5 s slots).
 *
 * The nRF51 boots on its 16 MHz RC oscillator, so TIMER0 is clocked at
 * 16 MHz; PRESCALER 4 gives a 1 MHz tick and CC[0] = 500000 gives 0.5 s.
 *
 * Note: P0.00 / P0.01 are XL1 / XL2 when a 16 MHz crystal is fitted. They
 * are only usable as GPIO while the crystal is not used (internal RC clock
 * is the reset default). */
#ifndef LED_FIRST
#define LED_FIRST 3
#endif
#ifndef LED_LAST
#define LED_LAST 5
#endif

#if (LED_LAST) > 31
#error "LED_LAST must be 0..31"
#endif
#if (LED_FIRST) > (LED_LAST)
#error "LED_FIRST must be <= LED_LAST"
#endif

#define LED_MASK ((uint32_t)(((1UL << ((LED_LAST) + 1)) - 1UL) & \
                             ~((1UL << (LED_FIRST)) - 1UL)))

#define BLINK_HALF_PERIODS 20   /* 20 x 0.5 s = 10 s blinking per pin */
#define GAP_HALF_PERIODS   10   /* 10 x 0.5 s = 5 s all off between pins */

static void timer0_init_half_second(void)
{
    NRF_TIMER0->TASKS_STOP  = 1;
    NRF_TIMER0->TASKS_CLEAR = 1;
    NRF_TIMER0->MODE        = TIMER_MODE_MODE_Timer;
    NRF_TIMER0->BITMODE     = TIMER_BITMODE_BITMODE_32Bit;
    NRF_TIMER0->PRESCALER   = 4;      /* 16 MHz / 2^4 = 1 MHz */
    NRF_TIMER0->CC[0]       = 500000; /* 500 000 ticks = 0.5 s */
    NRF_TIMER0->SHORTS      = TIMER_SHORTS_COMPARE0_CLEAR_Msk;
    NRF_TIMER0->EVENTS_COMPARE[0] = 0;
    NRF_TIMER0->TASKS_START = 1;
}

static void wait_half_period(void)
{
    while (NRF_TIMER0->EVENTS_COMPARE[0] == 0)
    {
        /* busy wait */
    }
    NRF_TIMER0->EVENTS_COMPARE[0] = 0;
}

int main(void)
{
    nrf_gpio_range_cfg_output(LED_FIRST, LED_LAST);
    timer0_init_half_second();

#if (LED_FIRST) == (LED_LAST)
    /* Single pin: plain continuous 1 Hz blink (no 10 s / 5 s slots). */
    {
        const uint32_t mask = (1UL << LED_FIRST);

        while (1)
        {
            NRF_GPIO->OUTCLR = mask;    /* on (active low) */
            wait_half_period();
            NRF_GPIO->OUTSET = mask;    /* off */
            wait_half_period();
        }
    }
#else
    {
        uint32_t pin = LED_FIRST;

        while (1)
        {
            uint32_t i;
            uint32_t mask = (1UL << pin);

            /* Blink this pin on its own for 10 s. */
            NRF_GPIO->OUTSET = LED_MASK;   /* all off (active low) */
            for (i = 0; i < BLINK_HALF_PERIODS; i++)
            {
                if ((i & 1U) == 0U)
                {
                    NRF_GPIO->OUTCLR = mask;   /* on */
                }
                else
                {
                    NRF_GPIO->OUTSET = mask;   /* off */
                }
                wait_half_period();
            }

            /* All pins off for 5 s, then move on. */
            NRF_GPIO->OUTSET = LED_MASK;
            for (i = 0; i < GAP_HALF_PERIODS; i++)
            {
                wait_half_period();
            }

            pin = (pin >= LED_LAST) ? LED_FIRST : (pin + 1);
        }
    }
#endif
}
