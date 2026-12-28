# Media remote

Turns a Waveshare ESP32-S3-Touch-AMOLED-1.75C into a remote for Home Assistant media players. The music plays on the player, never on the board.

![Screens](screens.png)

- Tap the middle: play or pause. If the player is off, it turns on.
- Hold the middle: turn the player on or off.
- Tap left or right: previous or next track.
- Drag the ring: volume, sent when you let go.
- Tap −, + or the speaker: volume and mute, for a player that uses `volume_buttons.yaml` instead of the ring.
- Swipe: change player. The remote remembers the last one.
- After 60 seconds the screen goes black. The first tap only wakes it. Change this with `screen_off_after` in `ui.yaml`.

Behind the controls is the song's cover, when Apple's music search has one by the same artist. The board sends Apple the title and artist to find it.

Controls the player doesn't support are hidden.

## Before flashing

1. Put your players in `players.yaml`. For a different number, also change `PLAYER_COUNT` in `remote.h`. The build stops if you add players without raising it.
2. Set up the private values, as in [Private values](../README.md#private-values).

## After flashing

1. Add the device in Home Assistant with the `api_key` from 1Password.
2. In the ESPHome integration, open the device's settings and check "Allow the device to perform Home Assistant actions". Without it the screen updates but the buttons do nothing.

## Commands

Run the commands from the top folder of the repo.

```sh
op run --env-file op.env -- uv run esphome compile remote/remote.yaml   # build the board's firmware
uv run esphome compile remote/preview.yaml && uv run python remote/test/test_remote.py   # test on a Mac
```

The preview needs SDL2 (`brew install sdl2-compat`).
