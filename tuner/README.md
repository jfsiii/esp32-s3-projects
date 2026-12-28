# Saxophone tuner

Shows the note an alto saxophone is playing, as the player reads it: when the room hears A, it shows F♯. It needs only USB power. Sound stays on the board and nothing is recorded.

![Screens](screens.png)

From the top left: waiting, in tune, sharp, flat, low B♭, high F, F♯, B♭, and just after the playing stops.

- The ball holds the note's name. It floats above the ring when the note is sharp and below when it's flat. In tune, it settles into the ring and turns solid white.
- The staff shows the same note, from low B♭ to high F.
- When the playing stops, the last note stays, dimmed, for 10 seconds.
- In tune means within 20 cents (a fifth of a semitone). Change `in_tune_cents` in `tuner_ui.yaml`.

It hears one note at a time. A very soft low note can show an octave too high for up to a second.

Run the commands from the top folder of the repo.

```sh
uv run esphome compile tuner/tuner.yaml && uv run esphome upload tuner/tuner.yaml --device /dev/cu.usbmodem2101
bash tuner/test/sax_recordings.sh   # the note finder alone, on made-up notes and the University of Iowa's recordings
uv run esphome compile tuner/tuner_preview.yaml && uv run python tuner/test/test_tuner.py   # the screen, on a Mac
bash tuner/test/try_tuner.sh   # in a window, listening to the Mac's microphone
```

Every 10 seconds the log shows the note and the loudest sample. If that is often near 32767, lower `mic_gain` in `tuner.yaml`. The recordings and the window need ffmpeg (`brew install ffmpeg`).
