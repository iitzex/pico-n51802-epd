# spotify_epd — macOS Spotify「現正播放」→ 4.2″ 三色電子紙（BLE）

在 WFT0420CZ15（nRF51802、UC8176、400×300 黑白紅）上顯示 macOS Spotify
桌面版目前播放的歌曲：

- 右上：**160×160 專輯封面**（貼齊右上角，方圖裁切）
- 封面下方：右對齊，**先曲名、再歌手名**
  - 歌名：白字＋紅底（粗體）
  - 歌手：黑字

版面常數都在 [`render_spotify.py`](render_spotify.py) 開頭（`COVER_SIZE`、
`TEXT_TOP`、`MARGIN`、`RED` 等），要調大小/顏色只改那裡。

## 為什麼只有 host 端程式

參考專案（[`pico-cjtag-epd/examples/spotify_epd`](../../../pico-cjtag-epd/examples/spotify_epd)）
的 CC2640 沒有網路，所以 host 產生 bitplane、再由專用 C 韌體顯示。

這塊 nRF51802 已經有**通用 BLE 收圖韌體** [`firmware/apps/epd_ble.c`](../../firmware/apps/epd_ble.c)：
它只負責把 BLE 收到的兩個平面寫進面板 RAM。因此這裡不需要新的韌體，只要：

```
osascript 讀 Spotify → 下載封面 → 合成 400×300 圖
→ 沿用 tools/epd_send.py 的編碼（180° 旋轉 + 三色量化）
→ BLE 串流兩個 15000 B 平面 → REFRESH
```

## 前置

1. 主機：macOS、Spotify 桌面版（正在播放或暫停）。
2. Python 依賴（已裝在 `tools/.venv`）：

   ```sh
   python3 -m venv tools/.venv
   tools/.venv/bin/pip install -r examples/spotify_epd/requirements.txt
   ```

3. 標籤已燒 `epd_ble` 並在廣播：

   ```sh
   ./scripts/build.sh epd_ble
   ./scripts/flash.sh
   ```

## 用法

```sh
# 先只看版面（不碰 BLE），產生 spotify_preview.png / spotify_preview_epd.png
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --render-only

# 傳一張到面板（約 100 s 傳輸 + 16 s 刷新）
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py

# 持續更新：每 4 秒輪詢，只有歌/狀態變了才重傳（fingerprint 去重）
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --watch

# 只串流兩個平面、最後 ABORT（不刷新），用來測連線
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --dry-run

# Spotify 沒播放時顯示待機畫面
tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --once-on-stopped
```

或用 Makefile：

```sh
make -C examples/spotify_epd render
make -C examples/spotify_epd send
make -C examples/spotify_epd watch
```

其他選項：`--name`（預設 `N51802-EPD`）、`--address`（跳過掃描）、
`--interval`、`--force`、`--idle`。

## 兩張預覽

| 檔案 | 內容 |
|---|---|
| `spotify_preview.png` | 400×300 人眼視角（未量化） |
| `spotify_preview_epd.png` | 量化後、轉回人眼視角的實際面板效果（含抖動） |

`spotify_preview.png` 是合成結果；`spotify_preview_epd.png` 是把
`epd_send.encode()` 產生的兩個平面解碼、再轉回人眼方向，所以它等於
「送出去後面板會長怎樣」。兩張都是產生物，已列入 `.gitignore`。

## 更新節奏與限制

- 一次完整更新：傳 30000 B 約 **100 秒**（macOS 連線間隔 30 ms、每包 19 B），
  刷新約 **16 秒**。`--watch` 在傳輸期間不會讀 Spotify；若要縮短延遲，
  之後可改成只重傳變動的區域（目前面板是整張刷新）。
- 輪詢間隔預設 4 秒，會用 `state + name + artist + album + artwork_url`
  的 SHA-1 去重，避免同一首歌反覆刷新。
- 面板每次刷新後進入 deep sleep；下一次 `BEGIN` 會自動喚醒（約 1.3 s）。
- 中文字型優先序：Hiragino Sans GB W6 → STHeiti Medium → Arial Unicode →
  Helvetica。找不到就退回 PIL 預設字型（不保證中文）。

## 與參考專案的差異

只借用「用 osascript 讀 Spotify（免 Web API key）」與整體版面概念，
程式為自行實作；影像編碼與 BLE 協定直接沿用本專案已驗收的
[`tools/epd_send.py`](../../tools/epd_send.py) 與
[`firmware/apps/epd_ble.c`](../../firmware/apps/epd_ble.c)，沒有複製參考專案的
C 韌體或 Swift watcher。`--watch` 以輪詢實作（參考專案用
DistributedNotificationCenter/swiftc），在本用途下 4 秒延遲可忽略。
