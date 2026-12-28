"""Drives the desktop preview with real touches and a stand-in for Home Assistant.

Run: uv run esphome compile remote/preview.yaml && uv run python remote/test/test_remote.py
Screenshots land in remote/.esphome/snapshots/amoled-remote-preview/.
"""

import asyncio
import math
import pathlib
import struct
import subprocess
import sys

from aioesphomeapi import APIClient

import covers

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROGRAM = ROOT / ".esphome/build/amoled-remote-preview/.pioenvs/amoled-remote-preview/program"
SNAPSHOTS = ROOT / ".esphome/snapshots/amoled-remote-preview"
CENTER = 233
MAIN, PREVIOUS, NEXT = (233, 267), (109, 267), (357, 267)
QUIETER, LOUDER, MUTE = (153, 385), (313, 385), (233, 409)
LIVING, KITCHEN = "media_player.living_room", "media_player.kitchen"
KITCHEN_REMOTE = "remote.kitchen"
FULL = 4 | 1 | 16384 | 16 | 32 | 128 | 256  # volume, pause, play, previous, next, on, off

failures = []


def check(name, actual, expected):
    passed = actual == expected
    print(f"{'ok  ' if passed else 'FAIL'} {name}" + ("" if passed else f": got {actual}, wanted {expected}"))
    if not passed:
        failures.append(name)


def ring_point(percent):
    """Where on the ring a volume sits: it runs 290 degrees clockwise from 125."""
    angle = math.radians(125 + 290 * percent / 100)
    return round(CENTER + 208 * math.cos(angle)), round(CENTER + 208 * math.sin(angle))


class Remote:
    def __init__(self):
        self.client = APIClient("127.0.0.1", 16053, None)
        self.calls = []
        self.watched = set()

    async def connect(self):
        for _ in range(50):
            try:
                await self.client.connect(login=True)
                break
            except Exception:
                self.client = APIClient("127.0.0.1", 16053, None)
                await asyncio.sleep(0.1)
        _, services = await self.client.list_entities_services()
        self.services = {service.name: service for service in services}

    def attach(self):
        self.client.subscribe_home_assistant_states_and_services(
            on_state=lambda state: None,
            on_service_call=lambda call: self.calls.append((call.service, dict(call.data))),
            on_state_sub=lambda entity, attribute: self.watched.add((entity, attribute or None)),
        )

    async def do(self, name, **data):
        await self.client.execute_service(self.services[name], data)

    async def player(self, entity, state, **attributes):
        self.client.send_home_assistant_state(entity, None, state)
        for attribute in ("friendly_name", "media_title", "media_artist", "volume_level", "supported_features"):
            self.client.send_home_assistant_state(entity, attribute, str(attributes.get(attribute)))
        await asyncio.sleep(0.25)

    async def snap(self, name):
        await asyncio.sleep(0.4)
        await self.do("snap", filename=name)
        await asyncio.sleep(0.2)

    async def touch(self, *path, hold=0.12):
        """Presses the first point, slides through the rest, lifts; returns the actions sent."""
        self.calls.clear()
        for x, y in path:
            await self.do("finger", x=x, y=y, down=True)
            await asyncio.sleep(hold if len(path) == 1 else 0.05)
        await self.do("finger", x=path[-1][0], y=path[-1][1], down=False)
        await asyncio.sleep(0.25)
        return list(self.calls)


def pixel(name, x, y):
    """The color of one pixel in a snapshot, as (red, green, blue)."""
    data = (SNAPSHOTS / f"{name}.bmp").read_bytes()
    start, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    depth = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (width * depth + 3) // 4 * 4
    row = height - 1 - y if height > 0 else y
    blue, green, red = data[start + row * stride + x * depth:][:3]
    return red, green, blue


def near(color, wanted):
    return all(abs(a - b) <= 14 for a, b in zip(color, wanted))


def slide(start, end, steps=8):
    return [(round(start[0] + (end[0] - start[0]) * i / steps), round(start[1] + (end[1] - start[1]) * i / steps))
            for i in range(steps + 1)]


async def run():
    remote = Remote()
    await remote.connect()
    await remote.do("select_slot", slot=0)  # the remote remembers the last player between runs
    await remote.snap("1-waiting")
    remote.attach()
    await asyncio.sleep(0.4)
    await asyncio.sleep(0.4)
    await remote.snap("1b-player-not-found")
    check("follows 6 values for each of 2 players, and the remote entity", len(remote.watched), 13)

    song = dict(friendly_name="Living Room TV", media_title="Dreams", media_artist="Fleetwood Mac",
                volume_level=0.35, supported_features=FULL)
    await remote.player(KITCHEN, "paused", friendly_name="Kitchen Speaker",
                        media_title="Déjà Vu: The Extremely Long Remastered Anniversary Title",
                        media_artist="Beyoncé", volume_level=0.8, supported_features=FULL)
    await remote.player(KITCHEN_REMOTE, "on")
    await remote.player(LIVING, "playing", **song)
    await remote.snap("2-playing")

    living = {"entity_id": LIVING}
    kitchen = {"entity_id": KITCHEN}
    await remote.touch((233, 139))  # wakes the screen if setup took longer than its 3 s timeout
    check("tap play/pause", await remote.touch(MAIN), [("media_player.media_play_pause", living)])
    check("tap next", await remote.touch(NEXT), [("media_player.media_next_track", living)])
    check("tap previous", await remote.touch(PREVIOUS), [("media_player.media_previous_track", living)])
    check("hold turns off, and only that", await remote.touch(MAIN, hold=1.1), [("media_player.turn_off", living)])
    check("no volume buttons without a remote entity", await remote.touch(LOUDER), [])
    check("tap on the title does nothing", await remote.touch((233, 139)), [])

    drag = [ring_point(percent) for percent in range(35, 61, 5)]
    calls = await remote.touch(*drag)
    check("ring drag sends one volume", [(name, data["entity_id"]) for name, data in calls],
          [("media_player.volume_set", LIVING)])
    check("ring drag lands near 60%", bool(calls) and abs(float(calls[0][1]["volume_level"]) - 0.6) <= 0.03, True)
    await remote.snap("3-volume")
    over_top = [ring_point(percent) for percent in range(35, 71, 3)]
    calls = await remote.touch(*over_top)
    check("ring drag across the top stays on this player", [data["entity_id"] for _, data in calls], [LIVING])
    check("and has not switched player", await remote.touch(NEXT), [("media_player.media_next_track", living)])

    check("swipe over the buttons presses nothing", await remote.touch(*slide((330, 267), (130, 267))), [])
    await remote.snap("4-paused-long-title")
    check("swipe left moved to the kitchen", await remote.touch(MAIN), [("media_player.media_play_pause", kitchen)])
    check("+ goes to the TV's remote", await remote.touch(LOUDER),
          [("remote.send_command", {"entity_id": KITCHEN_REMOTE, "command": "VOLUME_UP"})])
    check("- goes to the TV's remote", await remote.touch(QUIETER),
          [("remote.send_command", {"entity_id": KITCHEN_REMOTE, "command": "VOLUME_DOWN"})])
    check("speaker mutes through the TV's remote", await remote.touch(MUTE),
          [("remote.send_command", {"entity_id": KITCHEN_REMOTE, "command": "VOLUME_MUTE"})])
    check("volume buttons replace the ring", await remote.touch(ring_point(50)), [])
    check("slide on + sends nothing", await remote.touch(*slide(LOUDER, (313, 335))), [])
    await remote.player(KITCHEN_REMOTE, "off")
    check("no volume buttons while the remote entity is off", await remote.touch(LOUDER), [])
    check("no mute while the remote entity is off", await remote.touch(MUTE), [])
    await remote.player(KITCHEN_REMOTE, "on")
    check("slow swipe across play/pause never turns it off",
          await remote.touch(*slide((233, 267), (380, 267), steps=30)), [])
    check("slow swipe right moved back", await remote.touch(MAIN), [("media_player.media_play_pause", living)])
    check("vertical slide on next presses nothing", await remote.touch(*slide(NEXT, (357, 200))), [])
    check("vertical slide does not switch player", await remote.touch(MAIN), [("media_player.media_play_pause", living)])

    await remote.player(LIVING, "off", friendly_name="Living Room TV", supported_features=FULL)
    await remote.snap("5-off")
    check("tap turns it on", await remote.touch(MAIN), [("media_player.turn_on", living)])
    check("no next while off", await remote.touch(NEXT), [])
    check("no volume while off", await remote.touch(ring_point(80)), [])

    await remote.player(LIVING, "playing", friendly_name="Living Room TV", media_title="News",
                        volume_level=0.2, supported_features=1 | 16384)
    await remote.snap("6-limited")
    check("unsupported next is hidden", await remote.touch(NEXT), [])
    check("unsupported power does nothing on hold", [name for name, _ in await remote.touch(MAIN, hold=1.1)], [])

    await remote.player(LIVING, "unavailable", friendly_name="Living Room TV")
    await remote.snap("7-unavailable")
    check("unavailable player takes no taps", await remote.touch(MAIN), [])

    await remote.player(LIVING, "playing", **{**song, "media_title": "", "media_artist": ""})
    await remote.snap("7b-playing-untitled")

    await remote.player(LIVING, "playing", **song)
    await remote.touch((233, 139))
    await asyncio.sleep(1.5)
    await remote.snap("8a-awake-at-2s")
    await asyncio.sleep(1.8)
    await remote.snap("8b-asleep-after-3s")
    check("first tap only wakes the screen", await remote.touch(MAIN), [])
    check("second tap works", await remote.touch(MAIN), [("media_player.media_play_pause", living)])

    # Covers. The corners of the face hold nothing else, so their pixels show the cover alone.
    found = covers.Covers
    check("looked up the song by title and artist", "Dreams Fleetwood Mac" in found.searches, True)
    await remote.player(LIVING, "playing", **{**song, "supported_features": 1 | 16384})
    await asyncio.sleep(1.5)
    await remote.touch((233, 139))
    await remote.snap("9-cover")
    check("shows the matching artist's cover, full size", set(found.images), {"/rumours/466x466bb.jpg"})
    check("cover is upright and dimmed", [near(pixel("9-cover", x, y), wanted) for x, y, wanted in (
        (100, 200, (72, 28, 6)), (400, 200, (6, 28, 72)), (100, 330, (75, 69, 12)), (400, 330, (78, 78, 78)))], [True] * 4)
    check("buttons work over the cover", await remote.touch(MAIN), [("media_player.media_play_pause", living)])

    images = len(found.images)
    await remote.player(LIVING, "playing", **{**song, "media_title": "Carol", "media_artist": "Mary Mary"})
    await remote.touch((233, 139))
    await remote.snap("10-new-song")
    check("the old cover goes when the song changes", pixel("10-new-song", 100, 200), (0, 0, 0))
    await asyncio.sleep(1.5)
    await remote.touch((233, 139))
    await remote.snap("11-other-artist")
    check("searched for the new song", found.searches[-1], "Carol Mary Mary")
    check("skips another artist's cover", (len(found.images), pixel("11-other-artist", 100, 200)), (images, (0, 0, 0)))

    for title in ("Missing", "Broken"):
        await remote.player(LIVING, "playing", **{**song, "media_title": title})
        await asyncio.sleep(1.5)
        await remote.touch((233, 139))
        await remote.snap(f"12-{title.lower()}")
        check(f"{title.lower()} cover: tried it, stays black", (found.images[-1], pixel(f"12-{title.lower()}", 100, 200)),
              (f"/{title.lower()}/466x466bb.jpg", (0, 0, 0)))

    await remote.player(LIVING, "playing", **song)
    await asyncio.sleep(1.5)
    await remote.touch((233, 139))
    await remote.snap("13-cover-again")
    check("covers still work after a failed one", near(pixel("13-cover-again", 100, 200), (72, 28, 6)), True)
    await remote.player(LIVING, "off", friendly_name="Living Room TV", supported_features=FULL)
    await remote.touch((233, 139))
    await remote.snap("14-off-after-cover")
    check("no cover while off", pixel("14-off-after-cover", 100, 200), (0, 0, 0))

    await remote.client.disconnect()


# A snapshot never replaces an existing file, so clear the last run's.
for old in SNAPSHOTS.glob("*.bmp"):
    old.unlink()
covers.serve()
process = subprocess.Popen([PROGRAM], stdout=(ROOT / ".preview-run.log").open("w"), stderr=subprocess.STDOUT)
try:
    asyncio.run(asyncio.wait_for(run(), 90))
finally:
    process.terminate()
print(f"\n{len(failures)} failed" if failures else "\nall passed")
sys.exit(bool(failures))
