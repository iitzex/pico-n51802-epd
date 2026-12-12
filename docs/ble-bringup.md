# S130 bring-up on the nRF51802 tag

Record of getting the Nordic S130 SoftDevice running on this board
(WFT0420CZ15, nRF51802, 16 KB RAM). Everything below was measured on the
actual tag unless marked otherwise.

## Why S130

The SDK in `vendor/nrf5-sdk` (nRF5 SDK 12.3.0) ships S130, S132, S212 and
S332. S110 is not part of this SDK. S130 v2.0.1 is the nRF51 peripheral-only
stack and is the one used by dx838/tsl0922 EPD-nRF5 and uarix/nRF51-EPD on
nRF51802 hardware.

| item | value |
|---|---|
| SoftDevice | S130 v2.0.1 (`components/softdevice/s130/hex/s130_nrf51_2.0.1_softdevice.hex`) |
| flash layout | MBR `0x00000`–`0x00FFF`, SoftDevice `0x01000`–`0x1AFFF`, app `0x1B000`–`0x3FFFF` |
| RAM base used by the app | `0x20001FE8` (8168 B reserved for S130) |
| app RAM | `0x20001FE8`–`0x20003FFF` (8200 B) |
| LFCLK | `NRF_CLOCK_LF_SRC_SYNTH`, xtal accuracy 250 PPM (no 32.768 kHz crystal) |

Measured with `ble_probe`: `sd_ble_enable()` returns 0 and asks for
`0x20001FE8`, which matches `config/nrf51802_s130.ld`. Advertising and a
BLE connection both work; macOS `bleak` reported a 30 ms connection interval
and 720 ms supervision timeout after connecting.

## Boot flow gotcha (the one that cost the most time)

The S130 image is **MBR at 0x0 + SoftDevice at 0x1000**, not one flat
SoftDevice from 0x0. The MBR reset handler at `0x6D0`:

1. checks the MBR parameter page at `0xC00`,
2. reads `UICR.CLENR0` (`0x10001014`),
3. if `CLENR0 == 0xFFFFFFFF`: sets the exception-forwarding base
   (`RAM[0x20000000]`) to `0x1000`, loads SP from `[0x1000]` and starts the
   SoftDevice,
4. if `CLENR0` is programmed: sets the forwarding base to `CLENR0` and jumps
   straight to the application, **skipping the SoftDevice**.

The MBR SVC handler forwards every SVC except the MBR command (0x18) to
`[RAM[0] + 0x2C]`. With `CLENR0` programmed that is the application's vector
table, and the SDK startup's weak `SVC_Handler` is an infinite loop, so the
first `sd_softdevice_enable()` hangs. Symptom: `pc` parked in the app's
`SVC_Handler`, `ble_diag[0]` magic present, everything else zero.

So: **leave `UICR.CLENR0` erased.** The SoftDevice boot stub hard-codes the
application entry at `0x1B000` and starts it itself.

The S130 hex is also sparse (it leaves `0x800`–`0xFFF` and a few other pages
out). Programming it over an older bare-metal image leaves stale bytes in
those holes and the MBR takes the wrong boot path. `scripts/flash.sh`
mass-erases first.

## Reprogramming

```sh
./scripts/build.sh ble_probe     # apps starting with ble_ are built with SD=1
./scripts/flash.sh               # mass erase + S130 + app + verify + reset
```

`build.sh` writes `firmware/_build/sd.txt`; `flash.sh` uses it to decide
whether the SoftDevice is part of the image. Bare-metal apps are unaffected.

## `ble_probe` diagnostics

`ble_diag[16]` lives in the app's `.bss`; find it with:

```sh
arm-none-eabi-nm firmware/_build/nrf51802.out | grep ble_diag
```

| index | meaning |
|---|---|
| 0 | magic `0x424c4531` (`BLE1`) |
| 1 | state: 1 = SD enabled, 2 = advertising, 3 = connected |
| 2 | `sd_ble_enable()` return code |
| 3 | minimum app RAM base requested by the SD (`0x20001FE8`) |
| 4 | app RAM base used by the linker |
| 5 | last advertising data / advertising start error |
| 6 / 7 | connect / disconnect counters |
| 8 | last disconnect reason (`BLE_HCI_*`) |
| 9 / 10 / 11 | connection interval, slave latency, supervision timeout |
| 13 | last GAP event id |
| 14 / 15 | `GPIO->DIR` / `GPIO->OUT` (LED bits 3/4/5 must stay 0) |

Example after one connect/disconnect:

```
424c4531 00000002 00000000 20001fe8 20001fe8 00000000 00000001 00000001
00000013 00000018 00000000 00000048 00000000 00000011 00000000 00000000
```

`state` is back to 2 because the disconnect handler restarts advertising.

## Host-side scan/connect

macOS has no BLE CLI. Use a local venv:

```sh
python3 -m venv tools/.venv
tools/.venv/bin/pip install bleak pillow
```

`bleak` scans report `N51802-EPD`; connecting works without pairing. Note that
the GAP "Device Name" characteristic is not enabled in `ble_probe`, so read it
from the advertising data, not from `0x2A00`.

macOS caches a peripheral's GATT database under its identity address and does
not refresh it when the firmware changes. `epd_ble` therefore advertises with
a fixed random static address (`C0:FF:EE:00:00:02`, set with
`sd_ble_gap_address_set`), so a reflashed tag looks like a new peripheral.
If services still show up empty, change the lowest address byte.

## Time base: RTC1, not a TIMER

The nRF51x22 product specification limits **TIMER1 and TIMER2 to 8/16-bit**;
only TIMER0 is 32-bit, and S130 owns TIMER0. A 16-bit 1 MHz timer wraps every
65.5 ms, which silently broke `epd_now()`:

- `epd_wait_refresh()` returned after 39 ms instead of 15.4 s,
- the firmware-reported refresh duration was 26 ms instead of 18.6 s,
- the timeout comparisons could never become true.

`firmware/drivers/epd_uc8176.h` now uses **RTC1** (24-bit, 32768 Hz, wraps
every ~512 s). S130 uses RTC0/TIMER0, so RTC1 is free (the SDK's `app_timer`
uses it too). `epd_timer_init()` starts the LFCLK, which also makes the
bare-metal apps work; when the SD is enabled it restarts LFCLK with the
configured SYNTH source and the counter pauses for a moment at boot only.
`epd_delay_us()` converts to RTC ticks and masks the 24-bit delta, so a wrap
mid-delay cannot shorten it. Resolution is 30.5 µs.

## `epd_ble`: GATT and protocol

Built with `./scripts/build.sh epd_ble` (SD=1 is added automatically for
`ble_*`). Same UUIDs as uarix/nRF51-EPD so existing host tools can find it:

| item | UUID |
|---|---|
| service | `62750001-d828-918d-fb46-b6c11c675aec` |
| characteristic | `62750002-d828-918d-fb46-b6c11c675aec` (write, write-without-response, notify) |
| CCCD | `0x2902` on the characteristic |

Host writes, first byte is the opcode:

| op | payload | meaning |
|---|---|---|
| `0x01` | — | STATUS |
| `0x02` | plane, len_lo, len_hi | BEGIN a plane (0 = black, 1 = red, 15000 B) |
| `0x03` | 1–19 bytes | DATA, streamed straight into panel RAM |
| `0x04` | — | END, closes the plane |
| `0x05` | — | REFRESH (0x12 + BUSY wait + power off) |
| `0x06` | — | SLEEP |
| `0x07` | — | ABORT (drop frame, power off) |

Notifications are 8 bytes:

| op | fields |
|---|---|
| `0x81` | state, last_err, planes_done, plane, rx_lo, rx_hi, panel_on |
| `0x82` | plane, rc |
| `0x84` | plane, rc, rx_lo, rx_hi |
| `0x85` | rc, fallback, duration_lo, duration_hi |
| `0x86` / `0x87` | rc |

S130 v2.0.1 is BLE 4.1 and has no ATT MTU exchange, so the MTU is fixed at 23
and a write carries at most 20 bytes: 19 plane bytes per packet, 1579 packets
for the 30000-byte frame. DATA uses write requests (with response) as
backpressure; the panel RAM write itself is fast, the radio is the bottleneck.

Long operations (panel wake ~1.3 s, refresh ~16 s, sleep) are queued by the
BLE callback and run in the main loop; the callback only copies DATA and
queues notifications. `epd_ble_diag[16]` layout:

| index | meaning |
|---|---|
| 0 | magic `0x45504442` (`EPDB`) |
| 1 | state: 1 = SD enabled, 2 = advertising, 3 = connected |
| 2 / 3 / 4 | `sd_ble_enable()` rc, requested RAM base, linker RAM base |
| 5 | advertising start error |
| 6 / 7 / 8 | connect counter, disconnect counter, last disconnect reason |
| 9 / 10 / 11 | conn interval min, conn interval max (1.25 ms units), supervision timeout (10 ms units) |
| 12 | bytes received in the current/last plane |
| 13 | last opcode written by the host |
| 14 | last notification error |
| 15 | last refresh duration in ms |

## Host tool: `tools/epd_send.py`

```sh
python3 -m venv tools/.venv
tools/.venv/bin/pip install bleak pillow

tools/.venv/bin/python tools/epd_send.py --test      # generated test pattern
tools/.venv/bin/python tools/epd_send.py poster.png  # any image
tools/.venv/bin/python tools/epd_send.py --dry-run photo.jpg   # no refresh
```

The image is EXIF-corrected, cropped/fitted to 400×300, rotated 180° (the
panel is mounted upside down relative to its RAM addressing), classified into
black/red/white (ordered dithering for greys) and streamed as the two planes.
It times out on missing notifications and aborts the frame on a rejected
plane, so a broken link does not leave the panel half-loaded.

Measured on macOS (30 ms connection interval):

| step | result |
|---|---|
| STATUS | state 3, err 0 |
| planes | 15000 B each, END rc 0 |
| transfer | 99.9 s, ~300 B/s, no disconnect |
| REFRESH | 16126 ms firmware, 16169 ms host wall time, fallback 0 |
| SLEEP | rc 0, panel in deep sleep |
