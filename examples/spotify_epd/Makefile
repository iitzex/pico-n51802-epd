# Spotify now-playing -> WFT0420CZ15 over BLE.
# Run from this directory or pass -f; paths are resolved from the repo root.
#
#   make render   # compose the image and write preview PNGs (no BLE)
#   make send     # send the current track once
#   make watch    # poll Spotify and refresh when the track changes
#   make idle     # send the idle screen

SHELL := /bin/sh
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
PYTHON ?= $(ROOT)/tools/.venv/bin/python
SCRIPT := $(ROOT)/examples/spotify_epd/spotify_epd.py

.PHONY: render send watch idle

render:
	$(PYTHON) $(SCRIPT) --render-only

send:
	$(PYTHON) $(SCRIPT)

watch:
	$(PYTHON) $(SCRIPT) --watch

idle:
	$(PYTHON) $(SCRIPT) --idle
