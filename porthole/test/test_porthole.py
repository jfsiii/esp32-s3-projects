"""Runs the porthole on a Mac against made-up pictures, taps it, and checks what it draws."""

import asyncio
import datetime
import email.utils
import http.server
import io
import pathlib
import subprocess
import sys
import threading
import time

from aioesphomeapi import APIClient
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).parent.parent
SNAPSHOTS = ROOT / ".esphome/snapshots/amoled-porthole-preview"
PROGRAM = next((ROOT / ".esphome/build/amoled-porthole-preview").rglob("program"))
LOG = ROOT / ".preview-porthole.log"
MIDDLE = (233, 200)
RED, BLUE, GREEN, GOLD, GREY = (200, 30, 30), (30, 30, 200), (30, 160, 30), (220, 160, 20), (130, 130, 130)
failures = []


def picture(size, color, caption=None):
    """A disc like the real pictures, with a white top left quarter and, for Earth, the caption strip."""
    image = Image.new("RGB", (size, size))
    draw = ImageDraw.Draw(image)
    draw.ellipse((2, 2, size - 3, size - 3), fill=color)
    draw.rectangle((size * 0.3, size * 0.3, size * 0.4, size * 0.4), fill="white")
    if caption:
        draw.rectangle((0, caption, size, size), fill="white")
    data = io.BytesIO()
    image.save(data, "JPEG", quality=92)
    return data.getvalue()


class Space(http.server.BaseHTTPRequestHandler):
    earth = picture(678, RED, caption=662)
    sun, moon = picture(512, GOLD), picture(730, GREY)
    broken = set()
    asked = []

    def do_GET(self):
        self.asked.append(self.path)
        name = self.path[1:].split(".")[0]
        status = 503 if name in self.broken else 200
        body = getattr(Space, name) if status == 200 else b""
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Last-Modified", email.utils.formatdate(time.time() - 8.5 * 60, usegmt=True))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def check(name, actual, expected):
    passed = actual == expected
    print(f"{'ok  ' if passed else 'FAIL'} {name}" + ("" if passed else f": got {actual}, wanted {expected}"))
    if not passed:
        failures.append(name)


def color(name, x, y):
    data = (SNAPSHOTS / f"{name}.bmp").read_bytes()
    image = Image.open(io.BytesIO(data)).convert("RGB").getpixel((x, y))
    for label, wanted in dict(red=RED, blue=BLUE, green=GREEN, gold=GOLD, grey=GREY, white=(255,) * 3, black=(0,) * 3).items():
        if all(abs(a - b) <= 16 for a, b in zip(image, wanted)):
            return label
    return image


async def run():
    client = APIClient("127.0.0.1", 16054, None)
    for _ in range(50):
        try:
            await client.connect(login=True)
            break
        except Exception:
            client = APIClient("127.0.0.1", 16054, None)
            await asyncio.sleep(0.1)
    services = {service.name: service for service in (await client.list_entities_services())[1]}

    async def tap():
        for down in (True, False):
            await client.execute_service(services["finger"], dict(x=233, y=233, down=down))
            await asyncio.sleep(0.12)

    async def snap(name):
        await asyncio.sleep(0.3)
        await client.execute_service(services["snap"], dict(filename=name))
        await asyncio.sleep(0.2)
        return name

    await asyncio.sleep(1.5)
    first = await snap("1-earth")
    check("starts on Earth", color(first, *MIDDLE), "red")
    check("the way up is right", (color(first, 160, 160), color(first, 306, 160), color(first, 160, 306)), ("white", "red", "red"))
    check("NOAA's caption is off the screen", [color(first, x, 463) for x in (190, 233, 276)], ["red"] * 3)
    start = datetime.datetime(2026, 1, 1, tzinfo=datetime.timezone.utc)
    hour = int((datetime.datetime.now(datetime.timezone.utc) - start).total_seconds() // 3600) + 1
    if hour <= 8760:
        check("asks for this hour's Moon", f"/moon.{hour:04}.jpg" in Space.asked, True)

    before = [path for path in Space.asked if "earth" not in path]
    await tap()
    check("a tap shows the Sun", color(await snap("2-sun"), *MIDDLE), "gold")
    await tap()
    check("another shows the Moon", color(await snap("3-moon"), *MIDDLE), "grey")
    await tap()
    check("a third comes back to Earth", color(await snap("4-earth-again"), *MIDDLE), "red")
    check("taps download nothing", [path for path in Space.asked if "earth" not in path], before)
    check("says how old the picture is", "Showing Earth, updated 8 min ago" in LOG.read_text(errors="replace"), True)
    check("names the view after a tap", color("4-earth-again", 233, 342) != "red", True)

    Space.earth = picture(678, BLUE, caption=662)
    await asyncio.sleep(4.5)
    check("a new photo appears by itself", color(await snap("5-new-photo"), *MIDDLE), "blue")
    check("the name goes away", color("5-new-photo", 233, 363), "blue")
    Space.broken.add("earth")
    asked = len(Space.asked)
    await asyncio.sleep(4.5)
    check("keeps the old photo when a download fails", (len(Space.asked) > asked, color(await snap("6-failed"), *MIDDLE)), (True, "blue"))
    Space.broken.clear()
    Space.earth = picture(678, GREEN, caption=662)
    await asyncio.sleep(4.5)
    check("and recovers", color(await snap("7-recovered"), *MIDDLE), "green")
    await client.disconnect()


SNAPSHOTS.mkdir(parents=True, exist_ok=True)
for old in SNAPSHOTS.glob("*.bmp"):
    old.unlink()
server = http.server.ThreadingHTTPServer(("127.0.0.1", 16081), Space)
threading.Thread(target=server.serve_forever, daemon=True).start()
with LOG.open("wb") as log:
    process = subprocess.Popen([PROGRAM], cwd=ROOT, stdout=log, stderr=log)
    try:
        asyncio.run(asyncio.wait_for(run(), 60))
    finally:
        process.terminate()
        process.wait()
print(f"\n{len(failures)} failed" if failures else "\nall passed")
sys.exit(bool(failures))
