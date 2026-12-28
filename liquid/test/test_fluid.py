"""Runs the liquid on a Mac, tilts and pokes it, and checks what it draws. Add "blood" for the Blood one."""

import asyncio
import io
import pathlib
import subprocess
import sys

from aioesphomeapi import APIClient
from PIL import Image, ImageChops

ROOT = pathlib.Path(__file__).parent.parent
NAME = "amoled-fluid-blood-preview" if "blood" in sys.argv else "amoled-fluid-preview"
SNAPSHOTS = ROOT / ".esphome/snapshots" / NAME
PROGRAM = next((ROOT / ".esphome/build" / NAME).rglob("program"))
failures = []


def check(name, passed, detail=""):
    print(f"{'ok  ' if passed else 'FAIL'} {name}" + ("" if passed else f": {detail}"))
    if not passed:
        failures.append(name)


def look(name):
    """Where the liquid is, how much there is, and its average color."""
    image = Image.open(io.BytesIO((SNAPSHOTS / f"{name}.bmp").read_bytes())).convert("RGB")
    wet = [(x, y, image.getpixel((x, y))) for x in range(0, 466, 6) for y in range(0, 466, 6) if max(image.getpixel((x, y))) > 24]
    count = max(1, len(wet))
    x, y = sum(w[0] for w in wet) / count, sum(w[1] for w in wet) / count
    return x, y, len(wet) / (78 * 78 * 0.785), [sum(w[2][c] for w in wet) / count for c in range(3)]


def changed(before, after):
    """How much of the picture differs, from 0 to 1."""
    pictures = [Image.open(SNAPSHOTS / f"{name}.bmp").convert("L") for name in (before, after)]
    return sum(value for value in ImageChops.difference(*pictures).point(lambda v: v > 40 and 1).getdata()) / 466**2


async def run():
    client = APIClient("127.0.0.1", 16055, None)
    for _ in range(50):
        try:
            await client.connect(login=True)
            break
        except Exception:
            client = APIClient("127.0.0.1", 16055, None)
            await asyncio.sleep(0.1)
    services = {service.name: service for service in (await client.list_entities_services())[1]}

    async def act(action, **data):
        await client.execute_service(services[action], data)

    async def snap(name, after=2.5):
        await asyncio.sleep(after)
        await act("snap", filename=name)
        await asyncio.sleep(0.3)
        return look(name)

    x, y, wet, color = await snap("1-flat")
    check("draws a pool on black", 0.2 < wet < 0.6, wet)
    check("metal is grey", max(color) - min(color) < 40, color)
    await act("world", tilt_x=0.0, tilt_y=1.0, loudness=0.0)
    x, down, _, _ = await snap("2-down")
    check("runs to the bottom", down > 310, down)
    await act("world", tilt_x=1.0, tilt_y=0.0, loudness=0.0)
    right, _, _, _ = await snap("3-right")
    check("runs to the right", right > 310, right)
    await act("world", tilt_x=0.0, tilt_y=1.0, loudness=0.0)
    settled = await snap("4-settled", 4)
    await act("finger", x=233, y=340, down=True)
    await asyncio.sleep(0.1)
    await act("finger", x=233, y=340, down=False)
    await snap("5-tap", 0.1)
    splash = changed("4-settled", "5-tap")
    check("a tap changes the picture", splash > 0.03, splash)
    if "blood" in sys.argv:
        settled = await snap("6-calm", 9)  # still after about 8
        await snap("6-calm-later", 0.1)
        calm = changed("6-calm", "6-calm-later")
        check("it settles again", calm < 0.001, calm)
    await act("world", tilt_x=0.0, tilt_y=1.0, loudness=0.9)
    loud = await snap("6-loud", 0.8)
    if "blood" in sys.argv:
        await snap("6-loud-later", 0.1)
        shiver = changed("6-loud", "6-loud-later")
        check("a shout makes it shiver where it is", shiver > 0.002 and abs(loud[1] - settled[1]) < 15, (shiver, settled, loud))
    else:
        check("a shout lifts it", loud[1] < settled[1] - 15, (settled, loud))
    await act("world", tilt_x=0.0, tilt_y=0.0, loudness=0.0)
    await act("next_liquid")
    _, _, _, color = await snap("7-blood")
    check("the button changes the liquid", color[0] > 3 * color[1], color)
    await client.disconnect()


SNAPSHOTS.mkdir(parents=True, exist_ok=True)
for old in SNAPSHOTS.glob("*.bmp"):
    old.unlink()
with (ROOT / ".preview-fluid.log").open("wb") as log:
    process = subprocess.Popen([PROGRAM], cwd=ROOT, stdout=log, stderr=log)
    try:
        asyncio.run(run())
    finally:
        process.terminate()
        process.wait()
print("failed" if failures else "all passed")
sys.exit(bool(failures))
