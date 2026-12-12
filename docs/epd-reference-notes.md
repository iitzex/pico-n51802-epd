# 同一塊價籤的第三方韌體：架構筆記

這塊板子（WFT0420CZ15 + nRF51802 QFN48）有人在網路上做過完整韌體，值得對照。
本專案**沒有複製他們的程式碼**，但讀懂之後採用了其中一項關鍵手法（`0x71` 輪詢 BUSY），
並在這裡記錄其餘設計，方便之後要做 BLE 或圖片傳輸時少走冤枉路。

## 1. 相關專案

| 專案 | 說明 |
|---|---|
| [uarix/nRF51-EPD](https://github.com/uarix/nRF51-EPD) | 本筆記主要參考的版本（Keil、S110、網頁上位機） |
| [pengwon/epd42](https://github.com/pengwon/epd42) | 同源分叉，多了 `docs/`（UC8176 / UC8276 / IL0373 datasheet）與 ESP32-C3 替代板 |
| [tsl0922/EPD-nRF5](https://github.com/tsl0922/EPD-nRF5) | 上游專案，支援 nRF51/nRF52、日曆、OTA |

三個都是 GPL-3.0。參考 clone 放在 `vendor/nrf51-epd-ref/`（不進 git）。

## 2. 腳位與驅動：同一塊板

uarix 的 README 對「黑白紅三色版」寫：

```
MCU：nRF51802 (RAM 16K, ROM 256K)
驅動：EPD_4in2b_V2 (UC8276C)
屏幕：0A0B0C0D0E0F10
線圈：09
LED：03/04/05
```

`EPD/DEV_Config.c` 的出廠預設值（黑白版）是
`MOSI=5, SCLK=8, CS=9, DC=10, RST=11, BUSY=12, BS=13`，可見那串十六進位是照
**MOSI → SCLK → CS → DC → RST → BUSY → BS** 的順序排的。換成三色版就是：

| 訊號 | 他們的設定 | 我們實測 | 一致 |
|---|---|---|---|
| MOSI | P0.10 | P0.10 | ✅ |
| SCLK | P0.11 | P0.11 | ✅ |
| CS | P0.12 | P0.12 | ✅ |
| DC | P0.13 | P0.13 | ✅ |
| RST | P0.14 | P0.14 | ✅ |
| BUSY | P0.15 | P0.15 | ✅ |
| BS | P0.16 | P0.16 | ✅ |
| 線圈喚醒 | P0.09 | P0.09 | ✅ |
| LED | P0.03 / 0.04 / 0.05 | P0.03 / 0.04 / 0.05，低電位亮 | ✅ |

指令層也同一套：`0x04` PON、`0x00` PSR、`0x10`/`0x13` 各 15000 bytes、`0x12` DRF、
收尾 `0x50=0xF7` → `0x02` → `0x07=0xA5`。差異只有 PSR 長度：他們送一個 byte
（`0x0F`），我們這片必須送兩個（`0x0F 0x0D`），否則下一道指令會被當成第二個參數吃掉。

## 3. 值得理解的設計

### 3.1 沒有 framebuffer，圖片直接串進面板 GRAM

16 KB RAM 放不下 400×300 的雙平面（30000 bytes），所以他們**根本不存整張圖**：

```
上位機：兩張平面各自轉成 hex 字串
   03 10            ← 選黑白平面
   04 <38 bytes>    ← 一批資料，直接寫進面板的 GRAM
   04 <38 bytes>
   ...
   03 13            ← 選紅平面
   04 <38 bytes> ...
   05               ← DRF，面板開始刷新
```

MCU 收到 `04` 就把後面的 bytes 當 `0x10`/`0x13` 的資料一個一個送出去，
記憶體用量只跟 BLE 封包一樣大。我們現在的 `fill_plane()` / `epd_pattern.c`
其實是同樣的做法（邊算邊送），只是資料來源是自己產生的。

### 3.2 單一 GATT 特性的迷你指令協定

Service UUID `62750001-d828-918d-fb46-b6c11c675aec`（base `ec5a671c-…`，uuid16 `0x0001`），
characteristic `62750002-…`，只有 write / notify。所有操作都是一個 byte 的指令 + 參數：

| 指令 | 名稱 | 參數 |
|---|---|---|
| `0x00` | SET_PINS | 7 bytes：mosi, sclk, cs, dc, rst, busy, bs |
| `0x01` | INIT | 可帶 driver id（1 = 4in2、2 = 4in2_V2、3 = 4in2b_V2） |
| `0x02` | CLEAR | — |
| `0x03` | SEND_COMMAND | 1 byte 指令（上位機用 `03 10` / `03 13` 選平面） |
| `0x04` | SEND_DATA | N bytes 資料 |
| `0x05` | DISPLAY | — |
| `0x06` | SLEEP | — |
| `0x90` | SET_CONFIG | 整個 `epd_config_t` |
| `0x91` | SYS_RESET | — |
| `0x92` | SYS_SLEEP | 進入 system off |

設計重點：**韌體不懂圖片，只懂「送指令／送資料」**。換面板只要換 driver id，
換腳位只要送 `0x00`，不必重編韌體。

### 3.3 設定存在 flash 最後一頁

`pstorage` 註冊一個 block，位址是 `NRF_FICR->CODEPAGESIZE * (NRF_FICR->CODESIZE - 1)`
（最後一頁）。存的內容就是腳位 + driver id + 喚醒腳 + LED 腳。
上位機連上後會先收到一包 notify（目前設定），改完再寫回 `0x00` / `0x90`。

### 3.4 `0x71` 輪詢 BUSY（已採用）

```c
do {
    send_command(0x71);
    delay_ms(50);
} while (!read(BUSY));
```

這是我們從他們程式碼得到、且實測有效的一點：被動看 BUSY 永遠是高的，
但持續送 `0x71` 之後 BUSY 會反映波形進度。我們的量測與改法見
[`epd-uc8176.md`](epd-uc8176.md) §5，實作在
[`../firmware/drivers/epd_uc8176.h`](../firmware/drivers/epd_uc8176.h) 的 `epd_wait_refresh()`。
差別是我們多了「量不到就退回固定 20 秒」的保險。

### 3.5 三色抖動在上位機做

`html_archive/js/dithering.js` 有幾種把彩色圖轉成「黑白 + 紅」兩平面的方法：

| 模式 | 做法 |
|---|---|
| `none` | 只取亮度、固定門檻 |
| `bayer` | 4×4 ordered dithering |
| `floydsteinberg` | 擴散誤差 7/3/5/1 |
| `atkinson` | 擴散誤差 1/8 × 6 個鄰居 |
| `bwr_*` | 先找最近的調色盤顏色（黑/白/紅），再擴散 RGB 三通道誤差 |

平面編碼與我們的結論一致：黑白平面 `1 = 非黑`；紅平面 `0 = 紅`（送出前反相）。
若之後要做「把 PNG 轉成面板資料」的工具，這幾種演算法可以直接照著數學重寫，
不需要抄 JS。

### 3.6 休眠與喚醒

- 廣播 180 秒沒人連 → `sd_power_system_off()`
- 睡前把線圈腳 P0.09 設成 `NRF_GPIO_PIN_SENSE_HIGH`，NFC／無線充電感應出的電壓會把晶片叫醒
- 連線／斷線時 toggle LED（我們不需要）
- `DEV_Module_Exit()` 把 EPD 的 CS/DC/RST 拉低、關掉 SPI，斷線後不耗電

## 4. 我們採用與不採用的部分

| 項目 | 決定 | 理由 |
|---|---|---|
| `0x71` 輪詢 BUSY | **已採用** | 每屏省 4.6 s，且有失敗退回機制 |
| 無 framebuffer 串流 | 已经是我們的做法 | 我們的圖形也是邊算邊送 |
| BLE 指令協定 | **未做**，需要 SoftDevice | 256 KB flash 夠，但要先決定產品方向 |
| 設定存 flash | 未做 | 目前腳位固定，寫死比較單純 |
| 三色抖動 | 未做 | 屬於上位機／工具鏈，可獨立實作 |
| LED 指示 | 不採用 | 使用者要求不要閃燈 |
| 多 driver 函式表 | 不採用 | 只有一種面板，YAGNI |

## 5. 授權

uarix/nRF51-EPD、pengwon/epd42、tsl0922/EPD-nRF5 都是 **GPL-3.0**。
本專案的驅動是從這塊板子的原廠韌體自行逆向而來，沒有複製上述專案的程式碼；
若之後決定直接引用（例如 BLE 服務層），整個專案就必須以 GPL-3.0 釋出。
