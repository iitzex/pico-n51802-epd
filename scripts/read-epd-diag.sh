#!/bin/sh
# Dump the EPD test firmware's diagnostics over SWD.
#
# The EPD images keep their results in `volatile uint32_t epd_diag[]`, which
# lands at 0x20000028 with the current .bss layout. Then print GPIO DIR and
# OUT so it is obvious which pins the firmware drives.
#
# Usage: ./scripts/read-epd-diag.sh [address]
set -e
cd "$(dirname "$0")/.."

ADDR=${1:-0x20000028}

openocd -f debug/openocd.cfg \
    -c "adapter speed 250" \
    -c "init" \
    -c "halt" \
    -c "echo {== epd_diag (24 words) ==}" \
    -c "mdw $ADDR 24" \
    -c "echo {== GPIO DIR / OUT ==}" \
    -c "mdw 0x50000514 1" \
    -c "mdw 0x50000504 1" \
    -c "resume" \
    -c "shutdown"
