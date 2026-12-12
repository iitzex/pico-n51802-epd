#!/bin/sh
# Build one firmware image from firmware/apps/.
#
# Usage: ./scripts/build.sh [app]        (default: epd_fill_cycle)
#        ./scripts/build.sh --list
#
# Apps named ble_* (probes) or *_ble (BLE features) are linked against the
# S130 SoftDevice (SD=1) and use firmware/config/nrf51802_s130.ld; everything
# else builds bare-metal.
set -e
cd "$(dirname "$0")/.."

if [ "$1" = "--list" ] || [ "$1" = "-l" ]; then
    make -C firmware apps
    exit 0
fi

APP=${1:-epd_fill_cycle}

SD=0
case "$APP" in
    ble_*|*_ble) SD=1 ;;
esac

make -C firmware APP="$APP" SD="$SD" clean >/dev/null
make -C firmware APP="$APP" SD="$SD"

printf '%s\n' "$APP" > firmware/_build/app.txt
printf '%s\n' "$SD" > firmware/_build/sd.txt
echo
if [ "$SD" = "1" ]; then
    echo "built firmware/_build/nrf51802.hex   (app: $APP, S130 SoftDevice)"
else
    echo "built firmware/_build/nrf51802.hex   (app: $APP)"
fi
