#include <stdint.h>
#include <string.h>
#include "nrf.h"
#include "nrf_sdm.h"
#include "nrf_soc.h"
#include "ble.h"
#include "ble_gap.h"
#include "ble_gatts.h"
#include "softdevice_handler.h"
#include "app_error.h"
#include "epd_uc8176.h"

/* BLE image transfer for the WFT0420CZ15 tag (nRF51802, 16 KB RAM).
 *
 * There is no framebuffer: the 400x300 panel needs 15000 B per colour plane
 * and the app only owns 0x2000 B of RAM. Every BLE write is therefore pushed
 * straight into the panel controller's RAM, the same way epd_fill_cycle()
 * does it.
 *
 * Service (same UUIDs as uarix/nRF51-EPD so existing host tooling can find
 * it), one characteristic with write, write-without-response and notify:
 *
 *   service         62750001-d828-918d-fb46-b6c11c675aec
 *   characteristic  62750002-d828-918d-fb46-b6c11c675aec
 *
 * Host -> device, first byte of every write is an opcode:
 *   0x01 STATUS                       reply 0x81
 *   0x02 BEGIN <plane> <len_lo> <len_hi>     plane 0 = black, 1 = red
 *   0x03 DATA <1..20 bytes>           streamed straight to the panel
 *   0x04 END                          closes the plane
 *   0x05 REFRESH                      runs 0x12, waits, powers off
 *   0x06 SLEEP                        powers the panel off
 *   0x07 ABORT                        drops the frame and powers off
 *
 * Device -> host notifications are 8 bytes:
 *   0x81 status:  state, last_err, planes_done, plane, rx_lo, rx_hi, panel_on
 *   0x82 begin:   plane, rc
 *   0x84 end:     plane, rc, rx_lo, rx_hi
 *   0x85 refresh: rc, fallback, duration_lo, duration_hi
 *   0x86 sleep:   rc
 *   0x87 abort:   rc
 *
 * DATA writes use ATT write requests so each one only starts after the
 * previous one has been copied into the panel. With the S130 v2.0.1 stack
 * (BLE 4.1, no ATT MTU exchange) a write carries 20 bytes: 19 plane bytes.
 * A full 30000-byte frame is 1579 writes: measured 99.9 s on macOS, which
 * keeps the connection at its 30 ms interval. The panel refresh itself is
 * then ~16 s (BUSY polled through 0x71).
 *
 * The panel is mounted 180 degrees rotated relative to its RAM addressing,
 * so the host has to rotate the image before encoding. See
 * tools/epd_send.py.
 */

#define DEVICE_NAME              "N51802-EPD"
#define APP_ADV_INTERVAL         64        /* 40 ms */
#define APP_ADV_TIMEOUT_SECONDS  0         /* advertise forever */

#define EPD_WIDTH                400
#define EPD_HEIGHT               300
#define EPD_PLANE_BYTES          ((EPD_WIDTH / 8) * EPD_HEIGHT)

#define OP_STATUS                0x01
#define OP_BEGIN                 0x02
#define OP_DATA                  0x03
#define OP_END                   0x04
#define OP_REFRESH               0x05
#define OP_SLEEP                 0x06
#define OP_ABORT                 0x07

#define NT_STATUS                0x81
#define NT_BEGIN                 0x82
#define NT_END                   0x84
#define NT_REFRESH               0x85
#define NT_SLEEP                 0x86
#define NT_ABORT                 0x87

#define ERR_NONE                 0x00
#define ERR_NOT_ACTIVE           0x01
#define ERR_SHORT_PLANE          0x02
#define ERR_PLANES_MISSING       0x03
#define ERR_BAD_LENGTH           0x04

/* Commands that cannot run inside the BLE event handler, because they take
 * far longer than the connection supervision timeout. The handler only
 * records them; the main loop executes them. */
#define CMD_NONE                 0
#define CMD_BEGIN                1
#define CMD_REFRESH              2
#define CMD_SLEEP                3
#define CMD_ABORT                4

typedef struct
{
    uint8_t  len;
    uint8_t  data[8];
} note_t;

#define NOTE_QUEUE_LEN 4

volatile uint32_t epd_ble_diag[16] __attribute__((used));
volatile uint32_t epd_ble_fault[4] __attribute__((used));

/* epd_ble_diag layout (read over SWD):
 *   [0]  magic 0x45504442 ("EPDB")
 *   [1]  state: 1 = SoftDevice enabled, 2 = advertising, 3 = connected
 *   [2]  sd_ble_enable() return code
 *   [3]  app RAM base requested by the SoftDevice
 *   [4]  app RAM base the linker used (&__data_start__)
 *   [5]  advertising start error
 *   [6]  connect counter
 *   [7]  disconnect counter
 *   [8]  last disconnect reason
 *   [9]  connection interval min (1.25 ms units)
 *   [10] connection interval max (1.25 ms units)
 *   [11] supervision timeout (10 ms units)
 *   [12] bytes received in the current/last plane
 *   [13] last opcode written by the host
 *   [14] last notification error
 *   [15] last refresh duration in ms (firmware measurement)
 */

static ble_gap_adv_params_t m_adv_params;

static const uint8_t m_adv_data[] =
{
    0x02, 0x01, 0x06,
    0x0B, 0x09, 'N', '5', '1', '8', '0', '2', '-', 'E', 'P', 'D'
};

/* 62750001-d828-918d-fb46-b6c11c675aec in Nordic little-endian order.
 * S130 puts the 16-bit UUID into bytes 12-13, so those are zero in the base. */
static ble_uuid128_t m_base_uuid =
{
    .uuid128 = {0xEC, 0x5A, 0x67, 0x1C, 0xC1, 0xB6, 0x46, 0xFB,
                0x8D, 0x91, 0x28, 0xD8, 0x00, 0x00, 0x75, 0x62}
};

static uint8_t  m_uuid_type;
static uint16_t m_conn_handle = BLE_CONN_HANDLE_INVALID;
static uint16_t m_value_handle;
static uint16_t m_cccd_handle;
static volatile uint8_t m_notify_enabled;

static volatile uint8_t m_cmd;
static volatile uint8_t m_cmd_plane;
static volatile uint16_t m_cmd_len;
static volatile uint8_t m_abort_after_disconnect;

static uint8_t  m_panel_on;
static uint8_t  m_rx_active;
static uint8_t  m_rx_plane;
static uint16_t m_rx_count;
static uint8_t  m_planes_done;
static uint8_t  m_last_err;

static note_t   m_notes[NOTE_QUEUE_LEN];
static volatile uint8_t m_note_head;
static volatile uint8_t m_note_tail;

void app_error_fault_handler(uint32_t id, uint32_t pc, uint32_t info)
{
    epd_ble_fault[0] = id;
    epd_ble_fault[1] = pc;
    epd_ble_fault[2] = info;
    if (id == NRF_FAULT_ID_SDK_ERROR)
    {
        const error_info_t *e = (const error_info_t *)info;

        epd_ble_fault[3] = e->err_code;
    }
    for (;;)
    {
        __WFI();
    }
}

/* ---- notification queue ------------------------------------------------- */

static uint32_t irq_save(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

static void irq_restore(uint32_t primask)
{
    if (!primask)
    {
        __enable_irq();
    }
}

static void note_push(uint8_t op, uint8_t a, uint8_t b, uint8_t c, uint8_t d,
                      uint8_t e, uint8_t f, uint8_t g)
{
    uint32_t pm = irq_save();
    uint8_t next = (uint8_t)((m_note_head + 1) % NOTE_QUEUE_LEN);

    if (next != m_note_tail)
    {
        note_t *n = &m_notes[m_note_head];

        n->len = 8;
        n->data[0] = op;
        n->data[1] = a;
        n->data[2] = b;
        n->data[3] = c;
        n->data[4] = d;
        n->data[5] = e;
        n->data[6] = f;
        n->data[7] = g;
        m_note_head = next;
    }
    irq_restore(pm);
}

static void note_flush(void)
{
    while (m_note_tail != m_note_head)
    {
        note_t *n = &m_notes[m_note_tail];
        ble_gatts_hvx_params_t params;
        uint16_t len;
        uint32_t err;

        if (m_conn_handle == BLE_CONN_HANDLE_INVALID || !m_notify_enabled)
        {
            /* Host never subscribed; drop what queued up. */
            m_note_tail = (uint8_t)((m_note_tail + 1) % NOTE_QUEUE_LEN);
            continue;
        }

        len = n->len;
        memset(&params, 0, sizeof(params));
        params.type   = BLE_GATT_HVX_NOTIFICATION;
        params.handle = m_value_handle;
        params.offset = 0;
        params.p_len  = &len;
        params.p_data = n->data;

        err = sd_ble_gatts_hvx(m_conn_handle, &params);
        if (err == NRF_SUCCESS)
        {
            m_note_tail = (uint8_t)((m_note_tail + 1) % NOTE_QUEUE_LEN);
        }
        else
        {
            epd_ble_diag[14] = err;
            return;                 /* retry from the main loop */
        }
    }
}

/* ---- panel -------------------------------------------------------------- */

static void panel_sleep(void)
{
    if (!m_panel_on)
    {
        return;
    }

    epd_cmd(0x02);                  /* power off */
    epd_delay_ms(300);
    epd_cmd(0x07);                  /* deep sleep */
    epd_dat(0xA5);
    epd_delay_ms(300);
    epd_all_idle();

    m_panel_on   = 0;
    m_rx_active  = 0;
    m_planes_done = 0;
}

/* Power the panel up and put the controller in the state the stock firmware
 * uses. Takes ~1.3 s, so only ever call this from the main loop. */
static void panel_wake(void)
{
    if (m_panel_on)
    {
        return;
    }

    epd_reset();
    epd_cmd(0x04);                  /* power on */
    epd_delay_ms(1000);
    epd_cmd(0x00);                  /* panel setting */
    epd_dat(0x0F);
    epd_dat(0x0D);

    m_panel_on = 1;
}

static void plane_begin(uint8_t plane)
{
    panel_wake();
    epd_cmd(plane == 0 ? 0x10 : 0x13);
    m_rx_plane    = plane;
    m_rx_count    = 0;
    m_rx_active   = 1;
    m_last_err    = ERR_NONE;
    epd_ble_diag[12] = 0;
}

static uint32_t frame_refresh(void)
{
    uint32_t t0 = epd_now();
    uint32_t fallback;
    uint32_t elapsed;

    epd_cmd(0x12);
    (void)epd_wait_refresh(&fallback);

    if (fallback)
    {
        /* BUSY never reported progress (panel already asleep or the status
         * read failed). Keep the conservative fixed wait: the waveform was
         * measured at 15.4 s, so 20 s covers it. */
        elapsed = epd_now() - t0;
        if (elapsed < 20000000UL)
        {
            epd_delay_us(20000000UL - elapsed);
        }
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

    m_panel_on    = 0;
    m_rx_active   = 0;
    m_planes_done = 0;

    return (epd_now() - t0) / 1000UL;
}

/* ---- GATT --------------------------------------------------------------- */

static void write_handler(const uint8_t * data, uint16_t len)
{
    uint8_t op;
    uint16_t i;

    if (len == 0)
    {
        return;
    }

    op = data[0];
    epd_ble_diag[13] = op;

    switch (op)
    {
        case OP_STATUS:
            note_push(NT_STATUS,
                      m_conn_handle != BLE_CONN_HANDLE_INVALID ? 3 :
                      (epd_ble_diag[1] ? epd_ble_diag[1] : 0),
                      m_last_err, m_planes_done, m_rx_plane,
                      (uint8_t)m_rx_count, (uint8_t)(m_rx_count >> 8),
                      m_panel_on);
            break;

        case OP_BEGIN:
            if (len < 4 || data[1] > 1)
            {
                m_last_err = ERR_BAD_LENGTH;
                note_push(NT_BEGIN, data[1], ERR_BAD_LENGTH, 0, 0, 0, 0, 0);
                break;
            }
            m_cmd_plane = data[1];
            m_cmd_len   = (uint16_t)(data[2] | ((uint16_t)data[3] << 8));
            m_cmd       = CMD_BEGIN;
            break;

        case OP_DATA:
            if (!m_rx_active)
            {
                m_last_err = ERR_NOT_ACTIVE;
                break;
            }
            for (i = 1; i < len; i++)
            {
                epd_dat(data[i]);
            }
            m_rx_count = (uint16_t)(m_rx_count + (len - 1));
            epd_ble_diag[12] = m_rx_count;
            break;

        case OP_END:
            if (!m_rx_active)
            {
                m_last_err = ERR_NOT_ACTIVE;
                note_push(NT_END, m_rx_plane, ERR_NOT_ACTIVE, 0, 0, 0, 0, 0);
                break;
            }
            m_rx_active = 0;
            if (m_rx_count == EPD_PLANE_BYTES)
            {
                m_planes_done = (uint8_t)(m_planes_done | (1U << m_rx_plane));
                m_last_err = ERR_NONE;
            }
            else
            {
                m_last_err = ERR_SHORT_PLANE;
            }
            note_push(NT_END, m_rx_plane, m_last_err,
                      (uint8_t)m_rx_count, (uint8_t)(m_rx_count >> 8),
                      0, 0, 0);
            break;

        case OP_REFRESH:
            m_cmd = CMD_REFRESH;
            break;

        case OP_SLEEP:
            m_cmd = CMD_SLEEP;
            break;

        case OP_ABORT:
            m_cmd = CMD_ABORT;
            break;

        default:
            m_last_err = ERR_BAD_LENGTH;
            break;
    }
}

static void gatt_init(void)
{
    uint32_t err;
    ble_uuid_t service_uuid;
    ble_uuid_t char_uuid;
    ble_gatts_char_md_t char_md;
    ble_gatts_attr_md_t cccd_md;
    ble_gatts_attr_md_t attr_md;
    ble_gatts_attr_t    attr;
    ble_gatts_char_handles_t handles;
    uint16_t service_handle;
    uint8_t initial_value = 0;

    err = sd_ble_uuid_vs_add(&m_base_uuid, &m_uuid_type);
    APP_ERROR_CHECK(err);

    service_uuid.type = m_uuid_type;
    service_uuid.uuid = 0x0001;
    err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY,
                                   &service_uuid, &service_handle);
    APP_ERROR_CHECK(err);

    memset(&char_md, 0, sizeof(char_md));
    memset(&cccd_md, 0, sizeof(cccd_md));
    memset(&attr_md, 0, sizeof(attr_md));

    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.write_perm);
    cccd_md.vloc = BLE_GATTS_VLOC_STACK;

    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.write_perm);
    attr_md.vloc = BLE_GATTS_VLOC_STACK;
    attr_md.vlen = 1;

    char_md.char_props.write         = 1;
    char_md.char_props.write_wo_resp = 1;
    char_md.char_props.notify        = 1;
    char_md.p_cccd_md                = &cccd_md;

    char_uuid.type = m_uuid_type;
    char_uuid.uuid = 0x0002;

    memset(&attr, 0, sizeof(attr));
    attr.p_uuid    = &char_uuid;
    attr.p_attr_md = &attr_md;
    attr.init_len  = 1;
    attr.max_len   = 20;            /* ATT MTU 23 - 3 */
    attr.p_value   = &initial_value;

    err = sd_ble_gatts_characteristic_add(service_handle, &char_md, &attr,
                                          &handles);
    APP_ERROR_CHECK(err);

    m_value_handle = handles.value_handle;
    m_cccd_handle  = handles.cccd_handle;
}

/* ---- advertising / events ---------------------------------------------- */

static void advertising_start(void)
{
    uint32_t err = sd_ble_gap_adv_start(&m_adv_params);

    epd_ble_diag[5] = err;
    if (err == NRF_SUCCESS)
    {
        epd_ble_diag[1] = 2;
    }
}

static void advertising_init(void)
{
    uint32_t err;
    ble_gap_conn_sec_mode_t sec_mode;
    ble_gap_addr_t addr;

    /* macOS caches a peripheral's GATT database under its identity address and
     * does not refresh it when the firmware changes. A fixed random static
     * address keeps the tag's identity stable across reflashes but different
     * from the factory one, so tools see it as a new peripheral. */
    memset(&addr, 0, sizeof(addr));
    addr.addr_type = BLE_GAP_ADDR_TYPE_RANDOM_STATIC;
    addr.addr[0] = 0x02;
    addr.addr[1] = 0x00;
    addr.addr[2] = 0x00;
    addr.addr[3] = 0xEE;
    addr.addr[4] = 0xFF;
    addr.addr[5] = 0xC0;
    err = sd_ble_gap_address_set(BLE_GAP_ADDR_CYCLE_MODE_NONE, &addr);
    epd_ble_diag[5] = err;

    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&sec_mode);
    err = sd_ble_gap_device_name_set(&sec_mode,
                                     (const uint8_t *)DEVICE_NAME,
                                     strlen(DEVICE_NAME));
    APP_ERROR_CHECK(err);

    err = sd_ble_gap_adv_data_set(m_adv_data, sizeof(m_adv_data), NULL, 0);
    epd_ble_diag[5] = err;
    APP_ERROR_CHECK(err);

    memset(&m_adv_params, 0, sizeof(m_adv_params));
    m_adv_params.type        = BLE_GAP_ADV_TYPE_ADV_IND;
    m_adv_params.p_peer_addr = NULL;
    m_adv_params.fp          = BLE_GAP_ADV_FP_ANY;
    m_adv_params.interval    = APP_ADV_INTERVAL;
    m_adv_params.timeout     = APP_ADV_TIMEOUT_SECONDS;
}

static void connect_params_request(uint16_t conn_handle)
{
    ble_gap_conn_params_t params;

    /* Prefer a faster interval than the 30 ms macOS asks for. If the central
     * refuses, the current parameters stay in place. */
    params.min_conn_interval = 12;      /* 15 ms */
    params.max_conn_interval = 24;      /* 30 ms */
    params.slave_latency     = 0;
    params.conn_sup_timeout  = 400;     /* 4 s */
    (void)sd_ble_gap_conn_param_update(conn_handle, &params);
}

static void ble_evt_dispatch(ble_evt_t * p_ble_evt)
{
    switch (p_ble_evt->header.evt_id)
    {
        case BLE_GAP_EVT_CONNECTED:
            m_conn_handle = p_ble_evt->evt.gap_evt.conn_handle;
            m_notify_enabled = 0;
            m_cmd = CMD_NONE;
            m_rx_active = 0;
            epd_ble_diag[1] = 3;
            epd_ble_diag[6]++;
            epd_ble_diag[9]  = p_ble_evt->evt.gap_evt.params.connected.conn_params.min_conn_interval;
            epd_ble_diag[10] = p_ble_evt->evt.gap_evt.params.connected.conn_params.max_conn_interval;
            epd_ble_diag[11] = p_ble_evt->evt.gap_evt.params.connected.conn_params.conn_sup_timeout;
            connect_params_request(m_conn_handle);
            break;

        case BLE_GAP_EVT_DISCONNECTED:
            m_conn_handle = BLE_CONN_HANDLE_INVALID;
            m_notify_enabled = 0;
            m_rx_active = 0;
            m_cmd = CMD_NONE;
            m_abort_after_disconnect = m_panel_on;
            epd_ble_diag[1] = 2;
            epd_ble_diag[7]++;
            epd_ble_diag[8] = p_ble_evt->evt.gap_evt.params.disconnected.reason;
            advertising_start();
            break;

        case BLE_GATTS_EVT_WRITE:
        {
            ble_gatts_evt_write_t *w = &p_ble_evt->evt.gatts_evt.params.write;

            if (w->handle == m_value_handle)
            {
                write_handler(w->data, w->len);
            }
            else if (w->handle == m_cccd_handle && w->len == 2)
            {
                m_notify_enabled = (uint8_t)((w->data[0] | (w->data[1] << 8)) &
                                             BLE_GATT_HVX_NOTIFICATION);
            }
            break;
        }

        default:
            break;
    }
}

static void sys_evt_dispatch(uint32_t sys_evt)
{
    (void)sys_evt;
}

/* ---- main loop commands ------------------------------------------------- */

static void run_pending_command(void)
{
    uint8_t cmd = m_cmd;

    m_cmd = CMD_NONE;

    switch (cmd)
    {
        case CMD_BEGIN:
            if (m_cmd_len != EPD_PLANE_BYTES)
            {
                m_last_err = ERR_BAD_LENGTH;
                note_push(NT_BEGIN, m_cmd_plane, ERR_BAD_LENGTH, 0, 0, 0, 0, 0);
                break;
            }
            plane_begin(m_cmd_plane);
            note_push(NT_BEGIN, m_cmd_plane, m_last_err, 0, 0, 0, 0, 0);
            break;

        case CMD_REFRESH:
            if (m_planes_done != 0x03)
            {
                m_last_err = ERR_PLANES_MISSING;
                note_push(NT_REFRESH, ERR_PLANES_MISSING, 0, 0, 0, 0, 0, 0);
                break;
            }
            {
                uint32_t ms = frame_refresh();

                epd_ble_diag[15] = ms;
                note_push(NT_REFRESH, ERR_NONE, 0,
                          (uint8_t)ms, (uint8_t)(ms >> 8), 0, 0, 0);
            }
            break;

        case CMD_SLEEP:
            panel_sleep();
            m_last_err = ERR_NONE;
            note_push(NT_SLEEP, ERR_NONE, 0, 0, 0, 0, 0, 0);
            break;

        case CMD_ABORT:
            panel_sleep();
            m_last_err = ERR_NONE;
            note_push(NT_ABORT, ERR_NONE, 0, 0, 0, 0, 0, 0);
            break;

        default:
            break;
    }
}

int main(void)
{
    uint32_t err;
    uint32_t app_ram_base;
    ble_enable_params_t enable_params;
    nrf_clock_lf_cfg_t clock_lf_cfg;

    memset((void *)epd_ble_diag, 0, sizeof(epd_ble_diag));
    epd_ble_diag[0] = 0x45504442UL;      /* "EPDB" */

    epd_timer_init();
    epd_gpio_init();

    memset(&clock_lf_cfg, 0, sizeof(clock_lf_cfg));
    clock_lf_cfg.source        = NRF_CLOCK_LF_SRC_SYNTH;
    clock_lf_cfg.xtal_accuracy = 250;

    SOFTDEVICE_HANDLER_INIT(&clock_lf_cfg, NULL);
    epd_ble_diag[1] = 1;

    err = softdevice_enable_get_default_config(0, 1, &enable_params);
    APP_ERROR_CHECK(err);

    {
        extern uint32_t __data_start__;
        app_ram_base      = (uint32_t)&__data_start__;
        epd_ble_diag[4]   = app_ram_base;
    }

    err = sd_ble_enable(&enable_params, &app_ram_base);
    epd_ble_diag[2] = err;
    epd_ble_diag[3] = app_ram_base;
    APP_ERROR_CHECK(err);

    err = softdevice_ble_evt_handler_set(ble_evt_dispatch);
    APP_ERROR_CHECK(err);
    err = softdevice_sys_evt_handler_set(sys_evt_dispatch);
    APP_ERROR_CHECK(err);

    gatt_init();
    advertising_init();
    advertising_start();

    for (;;)
    {
        if (m_cmd != CMD_NONE)
        {
            run_pending_command();
            continue;
        }
        if (m_abort_after_disconnect)
        {
            m_abort_after_disconnect = 0;
            panel_sleep();
            continue;
        }
        note_flush();
        sd_app_evt_wait();
    }
}
