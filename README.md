# pico-n51802

nRF51802（ARM Cortex-M0，256 KB Flash / 16 KB RAM，QFN48）電子紙標籤的開發環境與測試韌體。
面板是 4.2 吋 400×300 三色（黑／白／紅）**WFT0420CZ15**，控制器為 UC8176（UC8276C 相容）。
除錯與燒錄走 Raspberry Pi Pico 跑自製 debugprobe（CMSIS-DAP）；目標板的 debug 排針在
參考專案的實板照片上標為 **SCK / SIO**，分別對應 SWDCLK / SWDIO，接到 Pico 的 GPIO12 / GPIO13。

## 目前狀態

| 項目 | 狀態 |
|---|---|
| 工具鏈 / SDK / 燒錄鏈路 | 可用，`Verified OK` |
| 板載 LED | P0.03 / P0.04 / P0.05 三顆，**低電位點亮**；目前測試韌體不驅動任何 LED |
| EPD 通訊 | 可用（SPI、0x71 狀態、`0x71` 輪詢 BUSY 皆確認） |
| EPD 全屏刷新 | 可用：黑 → 紅 → 白，每屏約 17.8 s（波形實測 15.4 s） |
| EPD 圖形 | 可用：黑圓／紅方／三色條紋位置與顏色正確（含 180° 座標修正） |
| BLE | 可用：S130 v2.0.1，`epd_ble` 自訂 GATT 服務可傳 400×300 三色圖 |
| BLE 傳圖 | 可用：`tools/epd_send.py` 串流兩個平面並刷新，實測 30000 B / 99.9 s |

## 目錄

```
firmware/                  nRF51802 目標板韌體（我們的程式碼）
├── Makefile               make APP=<name>；輸出 _build/nrf51802.hex
├── apps/
│   ├── ble_probe.c        S130 起機／廣播／連線診斷（BLE 傳圖的風險驗證）
│   ├── epd_ble.c          BLE 傳圖：自訂 GATT 服務 + 逐包寫入面板 RAM
│   ├── epd_fill_cycle.c   全屏三連刷：黑 → 10 s → 紅 → 10 s → 白
│   ├── epd_pattern.c      測試圖形：左上黑圓、中央紅方、右下三色條紋
│   ├── epd_busy_probe.c   量 0x71／BUSY 在刷新期間的變化（輪詢機制的依據）
│   ├── epd_probe.c        EPD 連線／BUSY／狀態的診斷韌體
│   └── pin_scan.c         逐腳掃描 GPIO（找 LED／測試點用）
├── drivers/
│   └── epd_uc8176.h       EPD 硬體層：腳位、SPI、reset、刷新等待、deep sleep
└── config/sdk_config.h

tools/
└── epd_send.py            主機端：PNG/JPEG → 黑/紅平面 → BLE 串流（bleak + Pillow）

examples/
└── spotify_epd/           macOS Spotify 現正播放 → 封面 + 歌名/歌手（BLE 傳圖）

probe/                     Pico debugprobe 的預編譯 UF2 與重建說明
├── debugprobe_on_pico.uf2 SWD 走 GPIO12/GPIO13 的版本
└── README.md

scripts/
├── build.sh               ./scripts/build.sh <app>
├── flash.sh               燒錄最後建置的影像並 verify
├── read-epd-diag.sh       以 SWD 讀回 epd_diag[]、GPIO DIR/OUT
├── build-debugprobe.sh    重建 probe 韌體（GPIO12/13）
└── gen-pinout.py          產生 docs/ 的 QFN48/QFN32 腳位圖

debug/openocd.cfg          CMSIS-DAP + nRF51（work area 8 KB）
docs/                      腳位圖、SWD 接線、EPD 指令序列與量測紀錄
vendor/                    第三方 SDK（不進 git，見下方「依賴」）
```

## 依賴

| 項目 | 版本 / 位置 |
|---|---|
| macOS | 26.6.2 (arm64) |
| Arm GNU Toolchain | 15.3.1，`/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi` |
| nRF5 SDK | 12.3.0（最後支援 nRF51 的版本）→ `vendor/nrf5-sdk` |
| Pico SDK | 2.x（建 probe 韌體用）→ `vendor/pico-sdk` |
| OpenOCD | 0.12.0+dev（Homebrew），CMSIS-DAP / ST-Link / FTDI，**無 J-Link driver** |
| pyOCD | 0.44.1（備援燒錄） |

`vendor/`、建置產物（`firmware/_build/`）與 `probe/*.uf2` 都不進 git。
安裝步驟（SDK 取得、`Makefile.posix`、probe 原始碼、工具鏈）見
[`docs/dependencies.md`](docs/dependencies.md)。

```sh
vendor/nrf5-sdk/    # nRF5 SDK 12.3.0 解壓後的內容
vendor/pico-sdk/    # git clone https://github.com/raspberrypi/pico-sdk
```

nRF5 SDK 的 `components/toolchain/gcc/Makefile.posix` 需指向本機工具鏈
（`GNU_INSTALL_ROOT`、`GNU_VERSION`）。

## 建置與燒錄

```sh
./scripts/build.sh --list          # 列出 apps/
./scripts/build.sh epd_fill_cycle  # 建置（輸出 firmware/_build/nrf51802.hex）
./scripts/flash.sh                 # 燒錄 + verify + reset
./scripts/read-epd-diag.sh         # SWD 讀回 epd_diag[] 與 GPIO 狀態
```

也可以直接用 make：

```sh
cd firmware
make APP=epd_pattern
make clean
```

每個 `apps/*.c` 都是獨立影像，固定輸出到 `firmware/_build/nrf51802.hex`；
`_build/app.txt` 記錄最後建置的是哪一個。

## 硬體

### EPD 接線（nRF51802 QFN48 ↔ WFT0420CZ15 FPC）

| nRF 腳 | QFN48 pin | FPC pin | 訊號 | 備註 |
|---|---|---|---|---|
| P0.09 | 15 | — | 線圈喚醒 | 目前不驅動 |
| P0.10 | 16 | 14 | MOSI / SDI | 4-wire SPI |
| P0.11 | 17 | 13 | SCLK | mode 0, MSB first |
| P0.12 | 18 | 12 | CS | 每個 byte 一個脈衝 |
| P0.13 | 19 | 11 | DC | 低 = command、高 = data |
| P0.14 | 20 | 10 | RST | 低動作 |
| P0.15 | 21 | 9 | BUSY | 只在持續送 `0x71` 時反映進度 |
| P0.16 | 22 | 8 | BS1 | 拉低 = 4-wire SPI |

細節、完整指令序列與量測數據見 [`docs/epd-uc8176.md`](docs/epd-uc8176.md)。

### SWD（Pico debugprobe）

| Pico | 目標板排針 | nRF51802 腳 | 備註 |
|---|---|---|---|
| GPIO12（pin 16） | SCK | SWDCLK（QFN48 pin 24 / QFN32 pin 16） | 與 SIO 對調會 `cannot read IDR` |
| GPIO13（pin 17） | SIO | SWDIO/nRESET（QFN48 pin 23 / QFN32 pin 15） | |
| GND | GND | VSS | 必須共地 |
| 3V3 | VCC | VDD | 目標板有獨立電源時不要接 |

排針另有 **P8 = UART0 TX（57600 8N1）**，可接到 probe 的 UART RX 看除錯輸出，
與 SWD 無關。板端標示是 **SCK / SIO**（參考專案的實板照片），不是 `SWDCLK` / `SWDIO`；
若出現 `cannot read IDR`，先確認這兩條線有沒有對調。

probe 韌體固定使用 GPIO12/GPIO13，重建方式見 [`probe/README.md`](probe/README.md)。
更新 probe 只能手動 BOOTSEL（debugprobe 沒有 USB reset interface，`picotool reboot` 無效）。

腳位圖與完整 SWD 說明：[`docs/pinout.md`](docs/pinout.md)。

### 其他板載 I/O

| nRF 腳 | 功能 | 備註 |
|---|---|---|
| P0.03 / P0.04 / P0.05 | LED1 / LED2 / LED3 | **低電位點亮**（active-low） |
| P0.08 | UART0 TX | 57600 8N1，接 probe UART RX |
| P0.09 | 線圈感應輸入 | 目前不驅動、也不當喚醒源 |

## 已驗證的流程

```
$ ./scripts/flash.sh
Info : nRF51802-xxxx(build code: xx) 256kB Flash, 16kB RAM
** Programming Finished **
** Verify Started **
** Verified OK **
** Resetting Target **
```

全屏三連刷的實測（`epd_fill_cycle`，SWD 讀回 `epd_diag[]`）：

| 欄位 | 值 |
|---|---|
| 每屏耗時 | 18348 / 18348 / 18352 ms |
| 總耗時 | 75037 ms（= 3×18.3 + 2×10 s） |
| 波形時間（`0x12` → BUSY 放開） | 15976 ms（不同次量測在 15.4–16.0 s 之間） |
| 黑平面 / 紅平面 | 各 15000 bytes |

## BLE 傳圖

```sh
python3 -m venv tools/.venv
tools/.venv/bin/pip install bleak pillow

./scripts/build.sh epd_ble     # ble_* 會自動帶 SD=1
./scripts/flash.sh

tools/.venv/bin/python tools/epd_send.py --test      # 內建三色測試圖
tools/.venv/bin/python tools/epd_send.py photo.jpg   # 任意圖片（裁切、旋轉、抖動）
```

韌體不存 framebuffer：每個 `0x03 DATA` 直接寫進 UC8176 的平面 RAM，所以
主機端要先做 180° 旋轉與三色編碼。實測（macOS、30 ms 連線間隔、
ATT MTU 23、每包 19 bytes）：

| 項目 | 值 |
|---|---|
| 傳輸 | 30000 B，1579 包，99.9 s（約 300 B/s） |
| 刷新 | 韌體計時 16126 ms（BUSY 輪詢），主機實測 16169 ms |
| 斷線 / 錯誤 | 0（`epd_ble_fault` 全 0） |

GATT 服務、封包格式與診斷欄位見
[`docs/ble-bringup.md`](docs/ble-bringup.md)。

### 範例：Spotify 現正播放

`examples/spotify_epd/` 在主機端用 `osascript` 讀 macOS Spotify、下載專輯封面，
合成 400×300 三色圖（封面 160×160 貼右上、封面下方先曲名再歌手名），再沿用
`tools/epd_send.py` 的編碼與 BLE 協定送到已燒 `epd_ble` 的標籤：

```sh
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --render-only  # 先看預覽
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py                # 傳一張
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --watch        # 換歌自動更新
```

說明與版面常數見 [`examples/spotify_epd/README.md`](examples/spotify_epd/README.md)。

## 注意事項

- `not enough working area available(requested 8192)` 是 OpenOCD nrf5 driver 的警告，
  即使 work area 設 8 KB 仍會出現；燒錄與 verify 都正常，可忽略。
- 燒錄時 `Adding extra erase range, 0x000004xx .. 0x000007ff` 也是正常行為。
- 若晶片被 UICR `RBPCONF`（PALL / PR0）鎖住，只能整片抹除解鎖（`nrf51 mass_erase`），
  資料會全失。
- nRF51802 只有 SWD、沒有 JTAG；SWDIO/nRESET 是專用腳，不是 P0.xx。
- P0.00 / P0.01 與 16 MHz 晶振共用。本板沒有外部晶振（跑內部 16 MHz RC），
  但仍不建議把這兩腳當一般 I/O。
- 本板 LED：P0.03 / P0.04 / P0.05 三顆，**低電位點亮**；`epd_*` 測試韌體完全不驅動 LED。
  先前的 `pin_scan` 預設只掃 P0.05~P0.07 且假設高電位點亮，才會漏掉 P0.03。

## 文件

| 文件 | 內容 |
|---|---|
| [`docs/epd-uc8176.md`](docs/epd-uc8176.md) | EPD 接線、已驗證指令序列、時序、平面編碼、除錯紀錄 |
| [`docs/ble-bringup.md`](docs/ble-bringup.md) | S130 起機流程、MBR/CLENR0 開機陷阱、`epd_ble` GATT/協定、主機工具 |
| [`docs/epd-reference-notes.md`](docs/epd-reference-notes.md) | 同一塊板的第三方韌體架構對照（BLE 協定、無 framebuffer 串流） |
| [`docs/pinout.md`](docs/pinout.md) | QFN48/QFN32 腳位、SWD 接線、已確認的 GPIO |
| [`docs/dependencies.md`](docs/dependencies.md) | 工具鏈與 SDK 安裝，讓 repo 不含第三方檔案 |
| [`probe/README.md`](probe/README.md) | probe 韌體建置與燒入 |
| `docs/*.svg` | QFN48 / QFN32 腳位圖、SWD 接線圖（由 `scripts/gen-pinout.py` 產生） |

## 參考

- 同一塊板子／面板的原廠韌體逆向：[bearice/eink-n51802](https://github.com/bearice/eink-n51802)
- 同型號價籤的第三方韌體：[uarix/nRF51-EPD](https://github.com/uarix/nRF51-EPD)、[pengwon/epd42](https://github.com/pengwon/epd42)、[tsl0922/EPD-nRF5](https://github.com/tsl0922/EPD-nRF5)（GPL-3.0）
- UC8276C 控制器整理：[tuhde/Periph wiki](https://github-wiki-see.page/m/tuhde/Periph/wiki/UC8276C)
- nRF51802 Product Specification v1.2（腳位、QFN 封裝）
