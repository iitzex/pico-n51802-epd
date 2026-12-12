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
| 14 / 15 | `GPIO->DIR` / `GPIO->OUT` (LED bits must stay 0) |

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
tools/.venv/bin/pip install bleak
```

`bleak` scans report `N51802-EPD`; connecting works without pairing. Note that
the GAP "Device Name" characteristic is not enabled in `ble_probe`, so read it
from the advertising data, not from `0x2A00`.
