# 依賴與環境安裝

這個 repo 只放我們自己的程式碼、文件與腳本。**第三方 SDK、工具原始碼、編譯產物都不進 git**
（`.gitignore` 排除 `vendor/`、`firmware/_build/`、`probe/*.uf2`），避免 repo 變成數百 MB。
換一台機器時照下面把東西放到指定位置即可。

| 依賴 | 版本 | 放哪裡 | 進 git |
|---|---|---|---|
| Arm GNU Toolchain | 15.3.1 | `/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi` | ✗（系統安裝） |
| nRF5 SDK | 12.3.0 | `vendor/nrf5-sdk/` | ✗ |
| Pico SDK | 2.x | `vendor/pico-sdk/` | ✗ |
| debugprobe 原始碼 | 對應 Pico SDK 版本 | `vendor/debugprobe-src/` | ✗ |
| OpenOCD | 0.12.0+dev（含 CMSIS-DAP，無 J-Link） | Homebrew | ✗ |
| pyOCD（備援） | 0.44.1 | pip | ✗ |

## 1. Arm GNU Toolchain

```sh
brew install --cask gcc-arm-embedded
# 或從 ARM 官網下載 arm-gnu-toolchain-15.3.rel1-darwin-arm64-arm-none-eabi.pkg
```

本專案使用 `/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi`。

## 2. nRF5 SDK 12.3.0

12.3.0 是最後一個支援 nRF51 系列的版本。從 Nordic 官網下載
`nRF5_SDK_12.3.0_d7731ad.zip` 後解壓成：

```
vendor/nrf5-sdk/
├── components/
├── examples/
└── ...
```

然後修改 `vendor/nrf5-sdk/components/toolchain/gcc/Makefile.posix`：

```make
GNU_INSTALL_ROOT := /Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi/bin/
GNU_VERSION := 15.3.1
GNU_PREFIX := arm-none-eabi
```

`firmware/Makefile` 預設的 `SDK_ROOT` 就是 `../vendor/nrf5-sdk`，也可以用
`make SDK_ROOT=/path/to/sdk` 覆蓋。

SDK 內建範例 `examples/peripheral/blinky/pca10028/blank/armgcc` 已用同一套工具鏈
（GCC 15.3.1、`-Werror`）建置成功，可當環境自我檢查。

## 3. Pico SDK

建置 Pico 上的 debugprobe 韌體用：

```sh
git clone --recurse-submodules https://github.com/raspberrypi/pico-sdk vendor/pico-sdk
```

`scripts/build-debugprobe.sh` 會把 `vendor/pico-sdk` 傳給 CMake 的 `PICO_SDK_PATH`。

## 4. debugprobe 原始碼（GPIO12/GPIO13 版）

```sh
git clone https://github.com/raspberrypi/debugprobe vendor/debugprobe-src
```

改 `vendor/debugprobe-src/include/board_pico_config.h` 這幾行：

```c
#define PROBE_PIN_OFFSET 12
#define PROBE_PIN_SWCLK (PROBE_PIN_OFFSET + 0)   // GPIO12
#define PROBE_PIN_SWDIO (PROBE_PIN_OFFSET + 1)   // GPIO13
```

然後：

```sh
./scripts/build-debugprobe.sh
# 產物 vendor/debugprobe-src/build/debugprobe_on_pico.uf2
# 並複製到 probe/debugprobe_on_pico.uf2（此檔案不進 git）
```

**必須**使用 `-DDEBUG_ON_PICO=ON`，否則會編成正式 Debug Probe 的腳位。燒入方式見
[`probe/README.md`](../probe/README.md)。

## 5. OpenOCD / pyOCD

```sh
brew install openocd          # 需含 CMSIS-DAP；Homebrew 版沒有 J-Link driver
pip install pyocd             # 備援燒錄：pyocd flash --target nrf51 <hex>
```

## 檢查清單

```sh
arm-none-eabi-gcc --version        # 15.3.1
openocd --version                  # 0.12.0 以上
ls vendor/nrf5-sdk/components      # SDK 就位
ls vendor/pico-sdk/pico_sdk_init.cmake
./scripts/build.sh --list          # 可列出 apps/
./scripts/build.sh epd_fill_cycle  # 應建置成功
```
