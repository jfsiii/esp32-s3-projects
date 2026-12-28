#!/bin/bash
# Opens the tuner in a window, listening to this Mac's microphone. Nothing is saved. Close it with Control-C.
# ffmpeg -f avfoundation -list_devices true -i "" lists the microphones; pass one's number to use it.
set -euo pipefail
cd "$(dirname "$0")/.."
uv run esphome -s headless false -s preview_name amoled-tuner-window compile tuner_preview.yaml > .esphome/try_tuner.log 2>&1 || { tail -20 .esphome/try_tuner.log; exit 1; }
program=$(find .esphome/build/amoled-tuner-window -name program -type f | head -1)
folder=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$folder"' EXIT
mkfifo "$folder/sound"
ffmpeg -nostdin -v error -y -f avfoundation -i ":${1:-default}" -ac 2 -ar 16000 -f s16le -flush_packets 1 "$folder/sound" &
echo "Listening. An alto's G shows as G; a piano's or a voice's B flat shows as G too."
TUNER_SOUND="$folder/sound" "$program" > .esphome/try_tuner.log 2>&1
