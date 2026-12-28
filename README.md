# ESP32-S3 projects

Four programs for a Waveshare ESP32-S3-Touch-AMOLED-1.75C. The board runs one at a time; flash the one you want.

## Liquid (`fluid.yaml`)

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

  The times are from `test/test_fluid.cpp` on the Mac. A top speed for each liquid keeps them close at 1 g; the settings differ more at small tilts. `feel_of` in `liquid/dish.blood` has the numbers. `-s pull N` (0 to 3) on the `esphome` command line sets where it starts.

`fluid.h` is the liquid and the drawing, `fluid_app.h` runs them on the chip's two cores. The particle forces come from the fluid on [Blood](https://github.com/anomalyco/blood)'s website (MIT). Every 10 seconds the log reports the frame rate, tilt and sound level.

```sh
uv run esphome compile fluid.yaml && uv run esphome upload fluid.yaml --device /dev/cu.usbmodem2101
clang++ -std=c++20 -O2 test/test_fluid.cpp -o /tmp/test_fluid && /tmp/test_fluid   # the liquid alone
uv run esphome compile fluid_preview.yaml && uv run python test/test_fluid.py      # the whole thing on a Mac
```

To see where the time goes, flash `fluid_profile.yaml` instead and run `uv run python test/profile_fluid.py`. It plays three scenes, checks both cores every millisecond, and prints the costliest functions and lines. Flash `fluid.yaml` again afterward.

### The same liquid in Blood (`fluid_blood.yaml`)

The physics, surface, painting, colors and loudness are written in [Blood](https://github.com/anomalyco/blood), in `liquid/`. The screen, sensors and tasks are still the C++ in `fluid_app.h`. Flash `fluid.yaml` to go back to the C++ liquid.

Blood can't build for this chip. `liquid/build.py` has Blood write out its LLVM code for 32-bit WebAssembly, `liquid/to_c.py` turns that into C, and the chip's own GCC compiles it. Blood doesn't support this, so the build is written for version 0.0.24.

```sh
python3 liquid/build.py   # after every change in liquid/
uv run esphome compile fluid_blood.yaml && uv run esphome upload fluid_blood.yaml --device /dev/cu.usbmodem2101
bash test/compare_to_c.sh   # the translated C against Blood's own build, bit for bit
uv run python test/bench_fluid.py   # times C++ and Blood on the board; flash fluid_blood.yaml again afterward
uv run esphome compile fluid_blood_preview.yaml && uv run python test/test_fluid.py blood
```

A failed check in Blood code prints `Blood trap` and the kind of check to the log, then restarts the board.

## Saxophone tuner (`tuner.yaml`)

Shows the note an alto saxophone is playing, as the player reads it: when the room hears A, it shows F♯. It needs only USB power. Sound stays on the board and nothing is recorded.

- The ball holds the note's name. It floats above the ring when the note is sharp and below when it's flat. In tune, it settles into the ring and turns solid white.
- The staff shows the same note, from low B♭ to high F.
- When the playing stops, the last note stays, dimmed, for 10 seconds.
- In tune means within 20 cents (a fifth of a semitone). Change `in_tune_cents` in `packages/tuner_ui.yaml`.

It hears one note at a time. A very soft low note can show an octave too high for up to a second.

```sh
uv run esphome compile tuner.yaml && uv run esphome upload tuner.yaml --device /dev/cu.usbmodem2101
bash test/sax_recordings.sh   # the note finder alone, on made-up notes and the University of Iowa's recordings
uv run esphome compile tuner_preview.yaml && uv run python test/test_tuner.py   # the screen, on a Mac
bash test/try_tuner.sh   # in a window, listening to the Mac's microphone
```

Every 10 seconds the log shows the note and the loudest sample. If that is often near 32767, lower `mic_gain` in `tuner.yaml`. The recordings and the window need ffmpeg (`brew install ffmpeg`).

## Porthole (`porthole.yaml`)

A window onto space as it looks now. Tap to change the view.

- **Earth:** NOAA's GOES-19 weather satellite, a new photo every 10 minutes.
- **Sun:** NASA's Solar Dynamics Observatory in extreme ultraviolet, checked every 15 minutes.
- **Moon:** NASA's drawing for this hour, with the right phase. The drawings cover 2026; later years reuse the hour of 2026 with nearly the same phase.

It needs Wi-Fi but not Home Assistant. If a download fails, the last picture stays and a tap shows its age.

```sh
op run --env-file op.env -- uv run esphome compile porthole.yaml   # see Private values
op run --env-file op.env -- uv run esphome upload porthole.yaml --device /dev/cu.usbmodem2101
uv run esphome compile porthole_preview.yaml && uv run python test/test_porthole.py   # test on a Mac
```

## Media remote (`remote.yaml`)

Turns a Waveshare ESP32-S3-Touch-AMOLED-1.75C into a remote for Home Assistant media players. The music plays on the player, never on the board.

![Screens](screens.png)

- Tap the middle: play or pause. If the player is off, it turns on.
- Hold the middle: turn the player on or off.
- Tap left or right: previous or next track.
- Drag the ring: volume, sent when you let go.
- Tap −, + or the speaker: volume and mute, for a player that uses `packages/volume_buttons.yaml` instead of the ring.
- Swipe: change player. The remote remembers the last one.
- After 60 seconds the screen goes black. The first tap only wakes it. Change this with `screen_off_after` in `packages/ui.yaml`.

Behind the controls is the song's cover, when Apple's music search has one by the same artist. The board sends Apple the title and artist to find it.

Controls the player doesn't support are hidden.

### Before flashing

1. Put your players in `packages/players.yaml`. For a different number, also change `PLAYER_COUNT` in `remote.h`. The build stops if you add players without raising it.
2. Set up the private values, as in [Private values](#private-values).

### After flashing

1. Add the device in Home Assistant with the `api_key` from 1Password.
2. In the ESPHome integration, open the device's settings and check "Allow the device to perform Home Assistant actions". Without it the screen updates but the buttons do nothing.

### Commands

```sh
op run --env-file op.env -- uv run esphome compile remote.yaml   # build the board's firmware
uv run esphome compile preview.yaml && uv run python test/test_remote.py   # test on a Mac
```

The preview needs SDL2 (`brew install sdl2-compat`).

## Private values

The porthole and the media remote need a Wi-Fi name and password, a key for Home Assistant and a password for updates over the air. They are in a 1Password item called `amoled-remote`. `op.env` says where; change it to match your own vault. `op run` passes them to the build. If you have more than one 1Password account, set `OP_ACCOUNT` to the right one's sign-in address first. The liquid and the tuner don't use them.

The firmware contains the values, and so can `.esphome/`. Don't share either one.
