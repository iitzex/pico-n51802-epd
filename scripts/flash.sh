#!/bin/sh
# Flash the last built image through CMSIS-DAP and verify it.
#
# Usage: ./scripts/flash.sh
#
# Build first with ./scripts/build.sh <app>.
set -e
cd "$(dirname "$0")/.."

HEX=firmware/_build/nrf51802.hex

if [ ! -f "$HEX" ]; then
    echo "no $HEX - run ./scripts/build.sh <app> first" >&2
    exit 1
fi

if [ -f firmware/_build/app.txt ]; then
    echo "app: $(cat firmware/_build/app.txt)"
fi

openocd -f debug/openocd.cfg -c "program $HEX verify reset exit"
