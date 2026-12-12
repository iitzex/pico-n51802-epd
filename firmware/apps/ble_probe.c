#include <stdint.h>
#include <string.h>
#include "nrf.h"
#include "nrf_sdm.h"
#include "nrf_soc.h"
#include "ble.h"
#include "ble_gap.h"
#include "softdevice_handler.h"
#include "app_error.h"

/* S130 bring-up probe for the WFT0420CZ15 tag (nRF51802, 16 KB RAM).
 *
 * This image does nothing but start the SoftDevice, advertise as
 * "N51802-EPD" and record what happens. It is the risk gate for the BLE image
 * transfer work: if this advertises and accepts a connection, the S130
 * stack fits and runs on this board.
 *
 * Clock source: SYNTH (derived from the 16 MHz HFCLK), 250 PPM. The reference
 * firmware for this exact tag (uarix/nRF51-EPD) also uses the SYNTH source,
 * so there is no 32.768 kHz crystal to rely on. Leaving xtal_accuracy at 0
 * still let sd_ble_gap_adv_start() return NRF_SUCCESS, but the tag never
 * showed up in a scan; 250 PPM is the value the stack needs.
 *
 * Memory: flash 0x1B000-0x3FFFF, RAM 0x20001FE8-0x20003FFF (see
 * config/nrf51802_s130.ld). sd_ble_enable() reports the minimum app RAM base
 * for the requested configuration; ble_diag[3] stores what it actually asked
 * for.
 *
 * Boot flow (important): the S130 image starts with the MBR at 0x0 and the
 * SoftDevice at 0x1000. UICR.CLENR0 must stay erased (0xFFFFFFFF). If it is
 * programmed, the MBR skips the SoftDevice and boots the application
 * directly, which routes every sd_* SVC to the application vector table's
 * weak SVC_Handler (an infinite loop). scripts/flash.sh mass-erases, writes
 * both images and leaves CLENR0 alone.
 *
 * ble_diag layout (read over SWD):
 *   [0]  magic 0x424c4531 ("BLE1")
 *   [1]  state: 1 = SoftDevice enabled, 2 = advertising, 3 = connected
 *   [2]  sd_ble_enable() return code
 *   [3]  app RAM base requested by the SoftDevice
 *   [4]  app RAM base the linker used (&__data_start__)
 *   [5]  last advertising data / advertising start error
 *   [6]  connect counter
 *   [7]  disconnect counter
 *   [8]  last disconnect reason (BLE_HCI_*)
 *   [9]  connection interval in 1.25 ms units (last connection)
 *   [10] slave latency (last connection)
 *   [11] supervision timeout in 10 ms units (last connection)
 *   [12] unused
 *   [13] last GAP event id seen
 *   [14] GPIO->DIR at the end (should stay 0x17C00)
 *   [15] GPIO->OUT at the end (LED bits must stay 0)
 */

#define DEVICE_NAME              "N51802-EPD"
#define APP_ADV_INTERVAL         64        /* 40 ms */
#define APP_ADV_TIMEOUT_SECONDS  0         /* advertise forever */

volatile uint32_t ble_diag[16] __attribute__((used));

static ble_gap_adv_params_t m_adv_params;

/* Flags (LE only, general discoverable) + complete local name "N51802-EPD". */
static const uint8_t m_adv_data[] =
{
    0x02, 0x01, 0x06,
    0x0B, 0x09, 'N', '5', '1', '8', '0', '2', '-', 'E', 'P', 'D'
};

static void advertising_start(void)
{
    uint32_t err = sd_ble_gap_adv_start(&m_adv_params);
    ble_diag[5] = err;
    if (err == NRF_SUCCESS)
    {
        ble_diag[1] = 2;
    }
}

static void advertising_init(void)
{
    uint32_t err;
    ble_gap_conn_sec_mode_t sec_mode;

    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&sec_mode);
    err = sd_ble_gap_device_name_set(&sec_mode,
                                     (const uint8_t *)DEVICE_NAME,
                                     strlen(DEVICE_NAME));
    APP_ERROR_CHECK(err);

    err = sd_ble_gap_adv_data_set(m_adv_data, sizeof(m_adv_data), NULL, 0);
    ble_diag[5] = err;
    APP_ERROR_CHECK(err);

    memset(&m_adv_params, 0, sizeof(m_adv_params));
    m_adv_params.type     = BLE_GAP_ADV_TYPE_ADV_IND;
    m_adv_params.p_peer_addr = NULL;
    m_adv_params.fp       = BLE_GAP_ADV_FP_ANY;
    m_adv_params.interval = APP_ADV_INTERVAL;
    m_adv_params.timeout  = APP_ADV_TIMEOUT_SECONDS;
}

static void ble_evt_dispatch(ble_evt_t * p_ble_evt)
{
    ble_diag[13] = p_ble_evt->header.evt_id;

    switch (p_ble_evt->header.evt_id)
    {
        case BLE_GAP_EVT_CONNECTED:
            ble_diag[1] = 3;
            ble_diag[6]++;
            ble_diag[9]  = p_ble_evt->evt.gap_evt.params.connected.conn_params.min_conn_interval;
            ble_diag[10] = p_ble_evt->evt.gap_evt.params.connected.conn_params.slave_latency;
            ble_diag[11] = p_ble_evt->evt.gap_evt.params.connected.conn_params.conn_sup_timeout;
            break;

        case BLE_GAP_EVT_DISCONNECTED:
            ble_diag[1] = 2;
            ble_diag[7]++;
            ble_diag[8] = p_ble_evt->evt.gap_evt.params.disconnected.reason;
            advertising_start();
            break;

        default:
            break;
    }
}

static void sys_evt_dispatch(uint32_t sys_evt)
{
    (void)sys_evt;
}

int main(void)
{
    uint32_t err;
    uint32_t app_ram_base;
    ble_enable_params_t enable_params;
    nrf_clock_lf_cfg_t clock_lf_cfg;

    memset((void *)ble_diag, 0, sizeof(ble_diag));
    ble_diag[0] = 0x424c4531UL;      /* "BLE1" */

    /* SYNTH: no 32.768 kHz crystal assumed (same as the reference firmware).
     * xtal_accuracy is still consumed by the stack to compute timing windows;
     * the SYNTH source is specified at 250 PPM. */
    memset(&clock_lf_cfg, 0, sizeof(clock_lf_cfg));
    clock_lf_cfg.source        = NRF_CLOCK_LF_SRC_SYNTH;
    clock_lf_cfg.xtal_accuracy = 250;

    SOFTDEVICE_HANDLER_INIT(&clock_lf_cfg, NULL);
    ble_diag[1] = 1;

    err = softdevice_enable_get_default_config(0, 1, &enable_params);
    APP_ERROR_CHECK(err);

    {
        extern uint32_t __data_start__;
        app_ram_base   = (uint32_t)&__data_start__;
        ble_diag[4]    = app_ram_base;
    }

    err = sd_ble_enable(&enable_params, &app_ram_base);
    ble_diag[2] = err;
    ble_diag[3] = app_ram_base;
    APP_ERROR_CHECK(err);

    err = softdevice_ble_evt_handler_set(ble_evt_dispatch);
    APP_ERROR_CHECK(err);
    err = softdevice_sys_evt_handler_set(sys_evt_dispatch);
    APP_ERROR_CHECK(err);

    advertising_init();
    advertising_start();

    for (;;)
    {
        sd_app_evt_wait();
        ble_diag[14] = NRF_GPIO->DIR;
        ble_diag[15] = NRF_GPIO->OUT;
    }
}
