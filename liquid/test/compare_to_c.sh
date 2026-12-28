#!/bin/bash
# Checks blood/to_c.py against Blood's own build for the Mac. Run blood/build.py first.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# Blood never joins a multiplication and an addition, so the C may not either.
sed -E 's/^((static )?void )liquid_(blood|dry|hear|lay|listen|look_from|mercury|paint|pour|smooth|span|splash|spots|step|step_as|wet_pixels)\(/\1in_c_\3(/' \
  blood/build/work/liquid-mac.c > "$work/in_c.c"
clang -O2 -fwrapv -fno-strict-aliasing -ffp-contract=off -w -c "$work/in_c.c" -o "$work/in_c.o"
clang++ -std=c++20 -O2 -Iblood/build test/compare_to_c.cpp "$work/in_c.o" blood/build/libliquid-mac.a -o "$work/compare"
"$work/compare"
