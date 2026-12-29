#!/bin/sh
# Builds a program's firmware with made-up Wi-Fi values, to check that it compiles.
# It has its own build folder, so it never replaces a build with your real values.
# Never put this firmware on a board.
set -eu
export WIFI_SSID=made-up WIFI_PASSWORD=made-up-password OTA_PASSWORD=made-up
API_KEY=$(openssl rand -base64 32)
export API_KEY
export ESPHOME_DATA_DIR="$PWD/.esphome/made-up"
uv run --no-sync esphome compile "$1"
