#!/bin/bash
# Fetches the University of Iowa's alto saxophone recordings and plays them to the tuner.
# https://theremin.music.uiowa.edu/MISaltosaxophone.html
set -euo pipefail
cd "$(dirname "$0")/.."
kept=.esphome/sax
site='https://theremin.music.uiowa.edu/sound%20files/MIS/Woodwinds/altosaxophone'
mkdir -p "$kept"
arguments=()
for style in NoVib.ff NoVib.mf NoVib.pp Vib.ff Vib.mf Vib.pp; do
  for span in Db3B3:49:59 C4B4:60:71 C5Ab5:72:80; do
    IFS=: read -r notes from to <<< "$span"
    name="AltoSax.$style.$notes"
    if [ ! -s "$kept/$name.raw" ]; then
      (curl -sSfL --max-time 90 -o "$kept/$name.aiff" "$site/$name.aiff" &&
        ffmpeg -v error -y -i "$kept/$name.aiff" -ac 1 -ar 16000 -f s16le "$kept/$name.part" &&
        mv "$kept/$name.part" "$kept/$name.raw" && rm "$kept/$name.aiff") &
    fi
    arguments+=("$kept/$name.raw" "$from" "$to")
  done
  wait
done
clang++ -std=c++20 -O2 -Wall -Wextra test/test_tuner.cpp -o "$kept/test_tuner"
"$kept/test_tuner" "${arguments[@]}"
