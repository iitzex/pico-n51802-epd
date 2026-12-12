#!/bin/sh
# Build one firmware image from firmware/apps/.
#
# Usage: ./scripts/build.sh [app]        (default: epd_fill_cycle)
#        ./scripts/build.sh --list
set -e
cd "$(dirname "$0")/.."

if [ "$1" = "--list" ] || [ "$1" = "-l" ]; then
    make -C firmware apps
    exit 0
fi

APP=${1:-epd_fill_cycle}

make -C firmware APP="$APP" clean >/dev/null
make -C firmware APP="$APP"

printf '%s\n' "$APP" > firmware/_build/app.txt
echo
echo "built firmware/_build/nrf51802.hex   (app: $APP)"
