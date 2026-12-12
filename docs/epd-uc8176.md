# WFT0420CZ15（4.2″ 400×300 三色）驅動筆記

| 項目 | 內容 |
|---|---|
| 面板 | WFT0420CZ15，4.2 吋，400×300，黑／白／紅（BWR） |
| 控制器 | 板主標示 **UC8276C**；同一面板的原廠韌體逆向結果顯示有兩個批次：UC8176（舊批）與 UC8179（新批）。本板行為與 **UC8176 序列**一致（[bearice/eink-n51802](https://github.com/bearice/eink-n51802)） |
| 介面 | 4-wire SPI（mode 0、MSB first），外加 DC / RST / BUSY / BS1 |
| 刷新 | `PON → DRF → POF`，全屏約 20 s；斷電後畫面保留 |
| 平面 | 兩張 1-bit 平面：黑白（15000 B）+ 紅（15000 B） |

## 1. 接線（nRF51802 QFN48）

| nRF 腳 | QFN48 pin | FPC pin | 訊號 | 方向 | 備註 |
|---|---|---|---|---|---|
| P0.09 | 15 | — | 線圈喚醒 | ? | 目前不驅動，只留輸入 |
| P0.10 | 16 | 14 | MOSI / SDI | 輸出 | |
| P0.11 | 17 | 13 | SCLK | 輸出 | |
| P0.12 | 18 | 12 | CS | 輸出 | 每個 byte 一個脈衝 |
| P0.13 | 19 | 11 | DC | 輸出 | 低 = command、高 = data |
| P0.14 | 20 | 10 | RST | 輸出 | 低動作 |
| P0.15 | 21 | 9 | BUSY | 輸入 | **此面板不可靠**，見 §5 |
| P0.16 | 22 | 8 | BS1 | 輸出 | 拉低 = 4-wire SPI；idle 拉高 |

實作在 [`../firmware/drivers/epd_uc8176.h`](../firmware/drivers/epd_uc8176.h)。

## 2. 已驗證的指令序列

這是實際刷出畫面的序列（原廠韌體逆向 + 本板實測）：

| 步驟 | 指令 | 資料 | 等待 | 說明 |
|---|---|---|---|---|
| 1 | — | — | 180 ms | RST 低 2 ms / 高 2 ms ×3，之後靜置 |
| 2 | `0x04` | — | ~1 s | PON，升壓 |
| 3 | `0x00` | `0x0F 0x0D` | — | PSR，**剛好兩個 byte** |
| 4 | `0x10` | 15000 B | — | DTM1：黑白平面 |
| 5 | `0x13` | 15000 B | — | DTM2：紅平面（送反相） |
| 6 | `0x12` | — | **20 s** | DRF，啟動 waveform |
| 7 | `0x50` | `0xF7` | 100 ms | VCOM / data interval |
| 8 | `0x02` | — | 300 ms | POF，關電 |
| 9 | `0x07` | `0xA5` | 300 ms | deep sleep |

### 關鍵：PSR 必須兩個 byte

曾經只送 `0x00 0x3F`（一個 byte），控制器會把**下一個 command byte 當成 PSR 的第二個參數**
吃掉，整串指令流錯位。症狀很明確：

| | 錯誤版 | 正確版 |
|---|---|---|
| DRF 的 BUSY 脈衝 | 21.9 ms | （無脈衝，見 §5） |
| 從 reset 到 POF 總時間 | 788 ms | 22.7 s |
| 畫面 | 不變 | 正常刷新 |

其他差異：錯誤版多送了 `0x01` 電源設定、`0x06` booster、PLL `0x30`、TRES `0x61`、CDI `0x50`，
而且把 PSR 放在 PON 之後。原廠序列**完全沒有**這些。

## 3. 平面資料格式

- 每 byte = 8 個 pixel，由左至右，MSB 先送
- 每列 400 / 8 = **50 bytes**，共 300 列 → **15000 bytes / 平面**
- 兩個平面都送完才下 `0x12`

| 想要的顏色 | 黑白平面 bit | 紅平面（邏輯）bit | 紅平面實際送出的 bit |
|---|---|---|---|
| 黑 | 0 | 0 | 1 |
| 白 | 1 | 0 | 1 |
| 紅 | 1 | 1 | **0** |

也就是「黑白平面：1 = 非黑」、「紅平面：邏輯 1 = 紅，但線路格式反相」。
原廠韌體同樣把紅平面反相後才送。

## 4. 座標方向

這片面板的 RAM 原點對應到**實際畫面的右下角**：照一般方向（左上原點）產生的圖，會出現在
旋轉 180° 的位置（左上黑圓跑到右下、右下條紋跑到左上）。

處理方式是在軟體鏡射兩個軸，不動控制器設定：

```c
#define DISPLAY_ROTATED_180 1

static int color_at(int x, int y)
{
    return pattern_color(EPD_WIDTH - 1 - x, EPD_HEIGHT - 1 - y);
}
```

見 [`../firmware/apps/epd_pattern.c`](../firmware/apps/epd_pattern.c)。

## 5. BUSY 要靠 `0x71` 才會動

這件事繞了一圈才弄清楚，結論跟第一版相反，所以保留整個過程：

- 閒置時 BUSY = **高電位**
- **被動盯** BUSY 做一次真正的刷新，**什麼都看不到**（曾據此下結論「BUSY 不可信」）
- 真正的原因是：這顆控制器要**持續送 `0x71` GET STATUS** 才會把刷新進度反映到 BUSY 上
- 每 100 ms 送一次 `0x71` 再取樣 BUSY，量到的結果：

| 時間 | BUSY | `0x71` 讀值 | 意義 |
|---|---|---|---|
| `0x12` 後 0 ms | 低 | `0x0E` | 波形開始 |
| 15393 ms | 高 | `0x8E` | 波形結束 |

也就是**實際刷新約 15.4 秒**，先前固定等 20 秒多了 4.6 秒。驗證程式是
[`../firmware/apps/epd_busy_probe.c`](../firmware/apps/epd_busy_probe.c)。

現在的 `epd_wait_refresh()`（[`../firmware/drivers/epd_uc8176.h`](../firmware/drivers/epd_uc8176.h)）分兩段：
先等 BUSY 拉低（2 s 內沒拉到就視為不回報），再等它放開（上限 25 s）。
任何一段失敗就**退回固定 20 秒**，不會因為量不到而提早收工。

其他 `0x71` 讀值（只用於診斷）：

| 情境 | 讀值 |
|---|---|
| 錯誤初始化、PON 前 | `0x12` |
| 錯誤初始化、PON 後 | `0x15` |
| 正確序列、PON 後 | `0x0A` |
| 正確序列、DRF 進行中 | `0x0E` |
| 正確序列、DRF 完成 | `0x8E` |

早期用錯誤指令流時量到的 71.9 ms（PON）與 21.9 ms（DRF）短脈衝是假象，不要拿來當基準。

> 參考專案 [bearice/eink-n51802](https://github.com/bearice/eink-n51802) 的筆記寫
> 「4.2″ 面板的 BUSY 沒接到板子上、原廠韌體從不讀 P15」。本專案在這塊板子上量到的則是
> 「被動讀不到、持續送 `0x71` 後 P15 會轉態」（上表）。兩者不影響功能：量不到就退回固定 20 秒。

## 6. 實測數據

`epd_fill_cycle`（黑 → 10 s → 紅 → 10 s → 白），SWD 讀回 `epd_diag[]`：

| 項目 | 固定 20 s 版 | 0x71 輪詢版 |
|---|---|---|
| 第 1 屏（黑） | 22363 ms | 17756 ms |
| 第 2 屏（紅） | 22363 ms | 17756 ms |
| 第 3 屏（白） | 22366 ms | 17760 ms |
| 總時間 | 87113 ms | **73294 ms** |
| `0x12` → BUSY 放開 | — | 15393 / 15393 / 15393 ms |
| 退回固定延遲次數 | — | 0 |

每屏剩下的固定成本：reset ~0.18 s、PON 1 s、送 30000 bytes ~0.4 s、收尾（`0x50`/`0x02`/`0x07`）~0.7 s。

換成 RTC1 計時基準後重測（同一個 `epd_fill_cycle`）：每屏 18348 / 18348 /
18352 ms，總 75037 ms，波形 15976 ms，退回 0 次。差異來自面板波形本身在
15.4–16.0 s 之間變動，不是計時誤差；`epd_now()` 的計時基準與選擇原因見
[`docs/ble-bringup.md`](ble-bringup.md#time-base-rtc1-not-a-timer)。

`epd_pattern` 的圖形（已被使用者目視確認）：

| 圖形 | 範圍 |
|---|---|
| 黑圓 | 圓心 (85, 85)、半徑 60 |
| 紅方 | x 150–250、y 100–200 |
| 三色條紋 | x 250–380、y 200–290，每條 10 px，黑→紅→白 循環 3 輪 |

預覽圖：[`epd_pattern_preview.png`](epd_pattern_preview.png)

## 7. 診斷記憶體（SWD 讀回）

測試韌體把結果放在 `volatile uint32_t epd_diag[]`，目前的 .bss 佈局固定在
**0x20000028**。用 `./scripts/read-epd-diag.sh` 可以直接 dump 24 個 word 加 GPIO DIR/OUT。

| 影像 | magic | 主要欄位 |
|---|---|---|
| `epd_fill_cycle` | `0x45504436`（EPD6） | stage、完成的屏數、總 ms、每屏 ms、波形等待 ms、退回次數、DIR/IN |
| `epd_pattern` | `0x45504435`（EPD5） | stage、兩平面 bytes、DRF 脈衝、總 ms、DIR/IN |
| `epd_busy_probe` | `0x45504437`（EPD7） | 0x71 輪詢次數、BUSY 為低的次數、轉態時間與狀態值 |
| `epd_probe` | `0x45504432`（EPD2） | BUSY 取樣、上/下拉測試、0x71 讀值 |

完整欄位定義在各 `apps/*.c` 檔頭註解。陣列起點可用
`arm-none-eabi-nm firmware/_build/nrf51802.out | grep epd_diag` 確認，
目前都是 `0x20000028`。

## 8. 除錯歷程（摘要）

1. 先做「通訊存活測試」：確認 SPI、BUSY、`0x71` 有反應 → 面板有回應
2. 依 Waveshare 風格序列刷圖 → 788 ms 就結束，畫面不動 → 追到 PSR 少一個 byte
3. 改用原廠逆向序列 → 22.7 s，畫面出現
4. 圖形位置旋轉 180° → 軟體鏡射座標
5. 顏色、位置全對 → 接上三連刷與 LED 關閉
6. 對照同型板第三方韌體（[`epd-reference-notes.md`](epd-reference-notes.md)）發現 BUSY 要配 `0x71`
   才會動 → 每屏 22.4 s 降到 17.8 s

## 9. 參考

- 同一塊板子的原廠韌體逆向：[bearice/eink-n51802](https://github.com/bearice/eink-n51802)
  （`src/panel_wft0420.c`、`src/epd_bus.c`）
- UC8276C 控制器整理：[tuhde/Periph wiki — UC8276C](https://github-wiki-see.page/m/tuhde/Periph/wiki/UC8276C)
- 同一塊板的第三方韌體：[uarix/nRF51-EPD](https://github.com/uarix/nRF51-EPD)（架構對照見
  [`epd-reference-notes.md`](epd-reference-notes.md)）
- nRF51802 Product Specification v1.2
