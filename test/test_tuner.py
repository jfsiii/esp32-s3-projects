"""Runs the tuner's screen on a Mac, plays it notes, and checks what it draws."""

import array
import asyncio
import io
import math
import pathlib
import subprocess
import sys
import tempfile

from aioesphomeapi import APIClient
from PIL import Image

ROOT = pathlib.Path(__file__).parent.parent
NAME = "amoled-tuner-preview"
SNAPSHOTS = ROOT / ".esphome/snapshots" / NAME
PROGRAM = next((ROOT / ".esphome/build" / NAME).rglob("program"))
BALL_X, MIDDLE = 317, 233
failures = []


def check(name, passed, detail=""):
    print(f"{'ok  ' if passed else 'FAIL'} {name}" + ("" if passed else f": {detail}"))
    if not passed:
        failures.append(name)


def write_note(path, concert, seconds):
    """A horn-like tone, as pairs of samples. 69 is the A that orchestras tune to; 0 is silence."""
    hz = 440 * 2 ** ((concert - 69) / 12)
    pairs = array.array("h")
    for i in range(int(seconds * 16000)):
        phase = 2 * math.pi * hz * i / 16000
        sample = 0 if concert == 0 else int(4000 * sum(s * math.sin((h + 1) * phase + h) for h, s in enumerate((0.4, 1, 0.6, 0.3))))
        pairs.extend((sample, sample))
    path.write_bytes(pairs.tobytes())


def bright(picture, box):
    """The middle height and the count of nearly white pixels in a box, and how bright its brightest is."""
    part = picture.crop(box)
    rows = [y for y in range(part.height) for x in range(part.width) if part.getpixel((x, y)) > 230]
    return (box[1] + sum(rows) / len(rows) if rows else None), len(rows), part.getextrema()[1]


async def run(folder):
    for _ in range(50):
        client = APIClient("127.0.0.1", 16056, None)
        try:
            await client.connect(login=True)
            break
        except Exception:
            await asyncio.sleep(0.1)
    services = {service.name: service for service in (await client.list_entities_services())[1]}

    async def show(name, concert, wait=1.2):
        if concert is not None:
            write_note(folder / f"{name}.raw", concert, 1.6)
            await client.execute_service(services["play"], {"filename": str(folder / f"{name}.raw")})
        await asyncio.sleep(wait)
        await client.execute_service(services["snap"], {"filename": name})
        await asyncio.sleep(0.3)
        picture = Image.open(io.BytesIO((SNAPSHOTS / f"{name}.bmp").read_bytes())).convert("L")
        outside = max(picture.getpixel((x, y)) for x in range(0, 466, 2) for y in range(0, 466, 2) if math.hypot(x - 232.5, y - 232.5) > 231)
        check(f"{name}: nothing is off the round glass", outside < 8, outside)
        return picture

    ball, head = (217, 40, 417, 426), (158, 40, 210, 426)
    idle = await show("1-waiting", None, 0.5)
    check("no note to begin with", bright(idle, head)[1] == 0)
    g = await show("2-g-in-tune", 58)
    in_tune = bright(g, ball)
    check("in tune, the ball is solid and in the middle", in_tune[1] > 15000 and abs(in_tune[0] - MIDDLE) < 12, in_tune)
    sharp = bright(await show("3-g-sharp-side", 58.4), ball)
    check("sharp, it's hollow and above", sharp[1] < 12000 and sharp[0] < MIDDLE - 40, sharp)
    flat = bright(await show("4-g-flat-side", 57.6), ball)
    check("flat, it's hollow and below", flat[1] < 12000 and flat[0] > MIDDLE + 40, flat)
    low = bright(await show("5-low-b-flat", 49), head)
    high = bright(await show("6-high-f", 80), head)
    check("low notes are low on the staff and high notes high", low[0] > MIDDLE + 60 and high[0] < MIDDLE - 90, (low, high))
    for name, concert in (("7-f-sharp", 57), ("8-b-flat", 61)):
        picture = await show(name, concert)
        sign, note = bright(picture, (120, 40, 156, 426)), bright(picture, (164, 40, 188, 426))
        check(f"{name}: the sign is level with its note", sign[1] > 20 and abs(sign[0] - note[0]) < 10, (sign, note))
    await show("9-middle-c", 51)
    resting = await show("10-stopped", 0, 0.8)
    check("afterward the note stays, dimmer", 80 < bright(resting, ball)[2] < 200, bright(resting, ball))
    await client.disconnect()


for old in SNAPSHOTS.glob("*.bmp"):  # taking one again would keep the old picture
    old.unlink()
process = subprocess.Popen([PROGRAM], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    with tempfile.TemporaryDirectory() as folder:
        asyncio.run(run(pathlib.Path(folder)))
finally:
    process.terminate()
print("all passed" if not failures else f"{len(failures)} failed")
sys.exit(bool(failures))
