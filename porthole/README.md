# Porthole

A window onto space as it looks now. Tap to change the view.

- **Earth:** NOAA's GOES-19 weather satellite, a new photo every 10 minutes.
- **Sun:** NASA's Solar Dynamics Observatory in extreme ultraviolet, checked every 15 minutes.
- **Moon:** NASA's drawing for this hour, with the right phase. The drawings cover 2026; later years reuse the hour of 2026 with nearly the same phase.

It needs Wi-Fi but not Home Assistant. If a download fails, the last picture stays and a tap shows its age.

Run the commands from the top folder of the repo.

```sh
op run --env-file op.env -- uv run esphome compile porthole/porthole.yaml   # see "Private values" in the main README
op run --env-file op.env -- uv run esphome upload porthole/porthole.yaml --device /dev/cu.usbmodem2101
uv run esphome compile porthole/porthole_preview.yaml && uv run python porthole/test/test_porthole.py   # test on a Mac
```
