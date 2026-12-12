# nRF51802 腳位圖與 SWD 接線

nRF51802 是 ARM Cortex-M0，**只有 SWD、沒有 JTAG**。SWDIO/nRESET 與 SWDCLK 是專用腳，
不是 P0.xx GPIO。

## 1. Pico（debugprobe）↔ nRF51802

![SWD 接線](swd-wiring.svg)

| Pico | 訊號 | 目標板排針 | nRF51802 QFN48 | nRF51802 QFN32 |
|---|---|---|---|---|
| GPIO12（pin 16） | SWCLK | **SCK** | pin 24 | pin 16 |
| GPIO13（pin 17） | SWDIO / nRESET | **SIO** | pin 23 | pin 15 |
| GND（pin 18 等） | GND | GND | VSS | VSS |
| 3V3 OUT（pin 36） | 供電（選用） | VCC | VDD | VDD |

- 兩邊**一定要共地**。
- 目標板有獨立電源時，只接 GND + SCK + SIO，不要接 Pico 的 3V3。
- 目標板 debug 排針的 **SCK / SIO** 是參考專案作者在實板照片上的**手寫註記**
  （`bearice/eink-n51802` 的 `docs/board.png`），不是原廠絲印，本專案沒有獨立驗證。
  它對應 SWCLK / SWDIO；
  若出現 `Error connecting DP: cannot read IDR`，先確認 SCK / SIO 兩條線有沒有對調；
  本專案早期紀錄是對調後才連上。
- 同一組排針另有 **P8 = UART0 TX（57600 8N1）**，可接 probe 的 UART RX 取得除錯輸出，
  與 SWD 無關。
- 本專案 Pico 上的 debugprobe 韌體是自製的，`PROBE_PIN_OFFSET = 12`，所以用 GPIO12/GPIO13；
  官方韌體用的是 GPIO2/GPIO3。重建與燒入方式見 [probe/README.md](../probe/README.md)。

## 2. QFN48（QFAA，6 × 6 mm）

![QFN48 腳位](nrf51802-qfn48-pinout.svg)

重點腳位：

| Pin | 名稱 | 說明 |
|---|---|---|
| 23 | SWDIO/nRESET | 除錯資料 + 系統重置（低電位動作） |
| 24 | SWDCLK | 除錯時脈 |
| 1, 12 | VDD | 電源 1.8–3.6 V |
| 13, 33, 34 | VSS | 接地 |
| 29 | DEC2 | 去耦 |
| 39 | DEC1 | 去耦 |
| 37, 38 | XC1, XC2 | 16 MHz 晶振 |

## 3. QFN32（QCAA，5 × 5 mm）

![QFN32 腳位](nrf51802-qfn32-pinout.svg)

重點腳位：

| Pin | 名稱 | 說明 |
|---|---|---|
| 15 | SWDIO/nRESET | 除錯資料 + 系統重置 |
| 16 | SWDCLK | 除錯時脈 |
| 1, 8 | VDD | 電源 |
| 9, 22, 23 | VSS | 接地 |
| 25, 26 | XC1, XC2 | 16 MHz 晶振 |

## 4. 使用注意

- **P0.00 / P0.01 = XL1 / XL2**（16 MHz 晶振）。只有在沒有啟用外部 16 MHz 晶振時才能當 GPIO。
  `firmware/apps/pin_scan.c` 目前掃描 **P0.03 ~ P0.05**（三顆 LED，每隻腳 1 Hz 閃 10 s、
  間隔 5 s；單腳時則持續閃），且以**低電位**點亮。
  本板沒有裝外部晶振（跑內部 16 MHz RC），所以這樣用沒問題；
  若換成有外部晶振的板子，不要把 P0.00 / P0.01 當一般 I/O 驅動。
- **P0.00 / P0.01 / P0.02 ... 的 ADC 對應**：P0.00 = AREF0、P0.01 = AIN2、P0.02 = AIN3 …
  （QFN32 的對應不同，見規格書 Table 2）。這些腳當數位輸出不受影響。
- 若晶片被 UICR `RBPCONF`（PALL / PR0）鎖住，只能整片抹除（`nrf51 mass_erase`）解鎖，
  UICR 也會一起被清掉。

## 5. 本板已確認的 GPIO

LED 資訊以 [bearice/eink-n51802](https://github.com/bearice/eink-n51802) 為準
（`src/nrf51_min.h` 的 `PIN_LED1..3 = 3/4/5`，`src/main.c` 的 `led_set()` 是
`on ? 0 : 1`，即**低電位點亮**），可再用 `firmware/apps/pin_scan.c`
（`./scripts/build.sh pin_scan`）逐顆確認（**QFN48** 封裝）：

| 腳位 | 結果 |
|---|---|
| P0.03 | LED1 |
| P0.04 | LED2 |
| P0.05 | LED3 |
| P0.06 | 無 LED |
| P0.07 | 無 LED |

三顆 LED 都是**低電位點亮（active-low）**：輸出 0 = 亮、1 = 暗。

> 早期版本的 `pin_scan` 只掃 P0.05~P0.07、又假設高電位點亮，所以漏掉 P0.03，
> 也把極性記反了。現在預設掃 P0.03~P0.05 並以低電位驅動。

判定封裝為 QFN48 的依據：QFN32 封裝沒有 P0.05 這隻腳，而 P0.05 的 LED3 會亮。

`epd_*` 系列的測試韌體完全不驅動 LED（`GPIO->DIR` 的 bit 3/4/5 保持 0）。

## 6. 其他板載 I/O

| nRF 腳 | 功能 | 備註 |
|---|---|---|
| P0.08 | UART0 TX | 57600 8N1，接 RP2040 debugprobe 的 UART RX |
| P0.09 | 線圈感應輸入 | 經耦合電容接線圈；目前不驅動、不當喚醒源 |

## 7. 產生腳位圖

QFN 的兩張圖是由 `scripts/gen-pinout.py` 產生的，腳位資料來自
nRF51802 Product Specification v1.2 的 Table 1 / Table 2：

```sh
python3 scripts/gen-pinout.py
```
