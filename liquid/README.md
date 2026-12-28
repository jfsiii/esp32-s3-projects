# Liquid

A round dish of liquid metal. It doesn't use Wi-Fi or Home Assistant, so it can only be flashed over USB.

- **Tilt** it and the liquid runs downhill. **Turn** it and the liquid lags behind.
- **Tap** to splash, **drag** to stir, **hold still** to draw it in.
- **Shout or clap** and it jumps. In the Blood version it only shivers where it is, and a turn carries it round in a circle; the jump and the old sideways lag are left in the original gravity setting. Sound only sets a loudness on the board; nothing is recorded or sent.
- Press the **BOOT button** to switch between mercury and blood. In the Blood version (`fluid_blood.yaml`) they are two liquids. In the C++ version only the colors change.
  - Mercury is thin and heavy: it pulls into a tight bead, runs, sloshes and springs off the wall.
  - Blood is thick: it spreads wider, creeps at its own pace, stops dead at the wall and drags along it.
- **Hold** the BOOT button for half a second to change how strong gravity is (Blood version only). The liquid jumps 1 to 4 times to say which one is on, and as many white dots stay near the top of the screen. The liquids stay the same at 2 to 4 jumps; only gravity changes.

  | Jumps | Gravity | Mercury crosses the dish at 1 g in | Blood |
  |---|---|---|---|
  | 1 | the original, as if through syrup; both liquids alike | 1.00 s | 1.00 s |
  | 2 | weak | 0.38 s | 0.53 s |
  | 3 | medium | 0.32 s | 0.47 s |
  | 4 | strong; it starts here | 0.28 s | 0.45 s |

  The times are from `test/test_fluid.cpp` on the Mac. A top speed for each liquid keeps them close at 1 g; the settings differ more at small tilts. `feel_of` in `blood/dish.blood` has the numbers. `-s pull N` (0 to 3) on the `esphome` command line sets where it starts.

`fluid.h` is the liquid and the drawing, `fluid_app.h` runs them on the chip's two cores. The particle forces come from the fluid on [Blood](https://github.com/anomalyco/blood)'s website (MIT). Every 10 seconds the log reports the frame rate, tilt and sound level.

Run the commands from the top folder of the repo.

```sh
uv run esphome compile liquid/fluid.yaml && uv run esphome upload liquid/fluid.yaml --device /dev/cu.usbmodem2101
clang++ -std=c++20 -O2 liquid/test/test_fluid.cpp -o /tmp/test_fluid && /tmp/test_fluid   # the liquid alone
uv run esphome compile liquid/fluid_preview.yaml && uv run python liquid/test/test_fluid.py      # the whole thing on a Mac
```

To see where the time goes, flash `fluid_profile.yaml` instead and run `uv run python liquid/test/profile_fluid.py`. It plays three scenes, checks both cores every millisecond, and prints the costliest functions and lines. Flash `fluid.yaml` again afterward.

## The same liquid in Blood (`fluid_blood.yaml`)

The physics, surface, painting, colors and loudness are written in [Blood](https://github.com/anomalyco/blood), in `blood/`. The screen, sensors and tasks are still the C++ in `fluid_app.h`. Flash `fluid.yaml` to go back to the C++ liquid.

Blood can't build for this chip. `blood/build.py` has Blood write out its LLVM code for 32-bit WebAssembly, `blood/to_c.py` turns that into C, and the chip's own GCC compiles it. Blood doesn't support this, so the build is written for version 0.0.24.

```sh
python3 liquid/blood/build.py   # after every change in blood/
uv run esphome compile liquid/fluid_blood.yaml && uv run esphome upload liquid/fluid_blood.yaml --device /dev/cu.usbmodem2101
bash liquid/test/compare_to_c.sh   # the translated C against Blood's own build, bit for bit
uv run python liquid/test/bench_fluid.py   # times C++ and Blood on the board; flash fluid_blood.yaml again afterward
uv run esphome compile liquid/fluid_blood_preview.yaml && uv run python liquid/test/test_fluid.py blood
```

A failed check in Blood code prints `Blood trap` and the kind of check to the log, then restarts the board.
