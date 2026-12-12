# Pico debugprobe（SWD 走 GPIO12 / GPIO13）

這台 Pico 跑的是自製 debugprobe 韌體，不是官方預編譯的 UF2：

| 項目 | 官方 `debugprobe_on_pico.uf2` | 本專案 |
|---|---|---|
| SWCLK | GPIO2 | **GPIO12** |
| SWDIO | GPIO3 | **GPIO13** |
| 建置選項 | `PICO_BOARD=pico` | `-DPICO_BOARD=pico -DDEBUG_ON_PICO=ON` |
| 腳位來源 | 官方 Debug Probe 硬體 | `include/board_pico_config.h`（`PROBE_PIN_OFFSET 12`） |

## 為什麼不用官方 UF2

官方 Pico 版固定用 GPIO2/GPIO3，本專案的接線在 GPIO12/GPIO13。改的是
`vendor/debugprobe-src/include/board_pico_config.h`：

```c
#define PROBE_PIN_OFFSET 12
#define PROBE_PIN_SWCLK (PROBE_PIN_OFFSET + 0)   // GPIO12
#define PROBE_PIN_SWDIO (PROBE_PIN_OFFSET + 1)   // GPIO13
```

注意 `DEBUG_ON_PICO` 必須 ON，否則建置會選正式 Debug Probe 的腳位，`board_pico_config.h`
不會生效。

## 建置

需要 `vendor/debugprobe-src` 與 `vendor/pico-sdk`（取得方式見
[`../docs/dependencies.md`](../docs/dependencies.md)）：

```sh
./scripts/build-debugprobe.sh
```

腳本會 configure/build，並把結果複製成 `probe/debugprobe_on_pico.uf2`。
這個 UF2 是編譯產物，**不進 git**，換機器請重新建置。

## 燒入 probe

debugprobe 韌體沒有 Pico SDK 的 USB reset interface，`picotool reboot` 無法叫它重開，
只能手動 BOOTSEL：

1. 拔掉 Pico 的 USB
2. 按住 BOOTSEL
3. 插回 Mac，會出現 `/Volumes/RPI-RP2/`
4. 把 `probe/debugprobe_on_pico.uf2` 複製進去（或 `cp` 後 `diskutil eject`）

## 接到目標板

| Pico | 目標板排針 | 備註 |
|---|---|---|
| GPIO12（pin 16） | **SCK** | = SWCLK；與 SIO 對調會 `cannot read IDR` |
| GPIO13（pin 17） | **SIO** | = SWDIO / nRESET |
| GND（pin 18 等） | GND | 必須共地 |
| 3V3（pin 36） | VCC | 目標板有獨立電源時不要接 |
| UART RX（選用） | P8 | 目標板 UART0 TX，57600 8N1 |

參考專案作者在實板照片上的**手寫註記**把目標板 debug 排針寫成 **SCK / SIO**
（不是原廠絲印，本專案未獨立驗證），對應晶片的 SWDCLK / SWDIO。該專案也是用
RP2040 debugprobe 同時接 SWD 與 UART（P8）。

## 連線確認

```sh
openocd -f debug/openocd.cfg
```

正常會看到：

```
Info : SWD DPIDR 0x0bb11477 DPv1
Info : [nrf51.cpu] Cortex-M0 r0p0 processor detected
Info : nRF51802-xxxx(build code: xx) 256kB Flash, 16kB RAM
```

`not enough working area available(requested 8192)` 是 OpenOCD nrf51 driver 的已知警告，
不影響燒錄與 verify。
