#!/bin/sh
# Flash the last built image through CMSIS-DAP and verify it.
#
# Usage: ./scripts/flash.sh
#
# Build first with ./scripts/build.sh <app>. If the app was built with the
# S130 SoftDevice (ble_* apps, firmware/_build/sd.txt = 1), the SoftDevice is
# programmed first in the same OpenOCD session.
set -e
cd "$(dirname "$0")/.."

HEX=firmware/_build/nrf51802.hex
SD_HEX=vendor/nrf5-sdk/components/softdevice/s130/hex/s130_nrf51_2.0.1_softdevice.hex

if [ ! -f "$HEX" ]; then
    echo "no $HEX - run ./scripts/build.sh <app> first" >&2
    exit 1
fi

if [ -f firmware/_build/app.txt ]; then
    echo "app: $(cat firmware/_build/app.txt)"
fi

SD=0
if [ -f firmware/_build/sd.txt ]; then
    SD=$(cat firmware/_build/sd.txt)
fi

if [ "$SD" = "1" ]; then
    if [ ! -f "$SD_HEX" ]; then
        echo "missing SoftDevice: $SD_HEX" >&2
        echo "see docs/dependencies.md" >&2
        exit 1
    fi
    echo "softdevice: $SD_HEX"
    # The S130 image is sparse and includes the MBR at 0x0, the SoftDevice at
    # 0x1000 and a hard-coded application entry at 0x1B000. Mass erase first:
    # stale bytes from an older bare-metal image in S130's erased pages make
    # the MBR take a wrong boot path. UICR.CLENR0 must stay erased
    # (0xFFFFFFFF); if it is programmed, the MBR skips the SoftDevice and
    # jumps straight to the app, so every sd_* SVC ends up in the app's
    # vector table instead of the SoftDevice.
    openocd -f debug/openocd.cfg \
        -c "init" \
        -c "halt" \
        -c "nrf51 mass_erase" \
        -c "program $SD_HEX verify" \
        -c "program $HEX verify" \
        -c "reset run" \
        -c "exit"
else
    # Mass erase here too. If the previous image was a SoftDevice build, the
    # MBR and S130 are still in 0x0-0x1AFFF; a bare-metal app linked at 0x0
    # would then be entered through the SoftDevice instead of the reset
    # vector, and its own vector table would be ignored. Erasing leaves a
    # clean 0x0-based image.
    openocd -f debug/openocd.cfg \
        -c "init" \
        -c "halt" \
        -c "nrf51 mass_erase" \
        -c "program $HEX verify" \
        -c "reset run" \
        -c "exit"
fi
