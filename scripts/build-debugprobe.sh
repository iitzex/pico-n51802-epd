#!/bin/sh
# Rebuild the Raspberry Pi Debug Probe (CMSIS-DAP) firmware used in this
# project and refresh the copy in probe/.
#
# The stock debugprobe_on_pico.uf2 drives SWD on GPIO2/GPIO3. This project
# uses GPIO12 (SWCLK) / GPIO13 (SWDIO), so vendor/debugprobe-src is patched at
# include/board_pico_config.h:
#
#   #define PROBE_PIN_OFFSET 12
#   #define PROBE_PIN_SWCLK (PROBE_PIN_OFFSET + 0)   // GPIO12
#   #define PROBE_PIN_SWDIO (PROBE_PIN_OFFSET + 1)   // GPIO13
#
# DEBUG_ON_PICO must be ON for board_pico_config.h to be used (otherwise the
# build selects the Debug Probe hardware pins).
#
# Usage: ./scripts/build-debugprobe.sh
set -e
cd "$(dirname "$0")/../vendor/debugprobe-src"

PICO_SDK_PATH="$(cd ../../vendor/pico-sdk && pwd)"

cmake -S . -B build -G Ninja \
      -DPICO_BOARD=pico \
      -DDEBUG_ON_PICO=ON \
      -DPICO_SDK_PATH="$PICO_SDK_PATH"
cmake --build build

cp build/debugprobe_on_pico.uf2 ../../probe/debugprobe_on_pico.uf2
echo
echo "copied to probe/debugprobe_on_pico.uf2"
echo "Flash: hold BOOTSEL, plug the Pico in, copy the UF2 to /Volumes/RPI-RP2/"
