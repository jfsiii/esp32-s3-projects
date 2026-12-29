# ESP32-S3 projects

Four programs for a Waveshare ESP32-S3-Touch-AMOLED-1.75C. The board runs one at a time; flash the one you want.

| Folder | What it does | Needs |
|---|---|---|
| [`liquid/`](liquid/) | A dish of mercury or blood to tilt, poke and shout at | USB power |
| [`tuner/`](tuner/) | Shows the note an alto saxophone is playing | USB power |
| [`porthole/`](porthole/) | The Earth, Sun and Moon as they look now | Wi-Fi |
| [`remote/`](remote/) | A remote for media players | Wi-Fi and Home Assistant |

`shared/` has what more than one of them uses: the board's screen and touch, the network settings, the picture loader and a pretend finger for the tests.

Each folder's README has its commands. Run them from this folder. They need [uv](https://docs.astral.sh/uv/), and the Mac previews need SDL2 (`brew install sdl2-compat`).

## Checks

GitHub runs these on every push. They need [mise](https://mise.jdx.dev/), and no board or private values.

```sh
mise run ci        # the tests and the Mac previews
mise run firmware  # compile all four programs, with made-up Wi-Fi values
```

The made-up builds go in `.esphome/made-up/`, away from your real ones. Don't flash them.

## Private values

The porthole and the media remote need a Wi-Fi name and password, a key for Home Assistant and a password for updates over the air. They are in a 1Password item called `amoled-remote`. `op.env` says where; change it to match your own vault. `op run` passes them to the build. If you have more than one 1Password account, set `OP_ACCOUNT` to the right one's sign-in address first. The liquid and the tuner don't use them.

The firmware contains the values, and so can `.esphome/`. Don't share either one.
