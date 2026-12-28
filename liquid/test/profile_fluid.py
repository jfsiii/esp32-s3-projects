"""Resets the board running fluid_profile.yaml, waits for its three scenes, and prints the costliest lines.

uv run python liquid/test/profile_fluid.py [port] [amoled-fluid-blood]
"""
import collections
import pathlib
import re
import subprocess
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem2101"
NAME = sys.argv[2] if len(sys.argv) > 2 else "amoled-fluid"
ELF = pathlib.Path(__file__).parent.parent / f".esphome/build/{NAME}/build/firmware.elf"
TOOLS = pathlib.Path.home() / "Library/Caches/esphome/idf/tools/xtensa-esp-elf"
ADDR2LINE = next(TOOLS.glob("*/*/bin/xtensa-esp32s3-elf-addr2line"))
LIMIT = 80

board = serial.Serial(PORT, 115200, timeout=0.2)
board.dtr, board.rts = False, True
time.sleep(0.15)
board.rts = False
hits, totals, pending = collections.defaultdict(collections.Counter), {}, b""
end = time.time() + LIMIT
done = False
while time.time() < end and not done:
    try:
        pending += board.read(8192)
    except serial.SerialException:  # the port goes away for a moment on reset
        time.sleep(0.3)
        try:
            board = serial.Serial(PORT, 115200, timeout=0.2)
        except serial.SerialException:
            pass
        continue
    *lines, pending = pending.split(b"\n")
    for raw in lines:
        line = re.sub(r"\x1b\[[0-9;]*m", "", raw.decode(errors="replace")).strip()
        if found := re.search(r"PC (\w+) (\d) ([0-9a-f]{8}) (\d+)$", line):
            hits[found[1], int(found[2])][found[3]] += int(found[4])
        elif found := re.search(r"PROFILE (\w+) core(\d) total (\d+)", line):
            totals[found[1], int(found[2])] = int(found[3])
        elif "PROFILE done" in line:
            done = True
        elif re.search(r"fluid:|abort|Guru|Backtrace|watchdog", line):
            print(line[:230])

addresses = sorted({address for counter in hits.values() for address in counter})
if not addresses:
    sys.exit("no samples arrived")
ROM = next(pathlib.Path.home().glob("Library/Caches/esphome/idf/tools/esp-rom-elfs/*/esp32s3_rev0_rom.elf"))


def look_up(elf, wanted):
    command = [ADDR2LINE, "-fCe", elf, *("0x" + address for address in wanted)]
    lines = subprocess.run(command, capture_output=True, text=True, check=True).stdout.splitlines()
    return dict(zip(wanted, zip(lines[::2], lines[1::2])))


found = look_up(ELF, addresses)
found |= look_up(ROM, [address for address in addresses if found[address][0] == "??"])
names = {}
for address in addresses:
    name, place = found[address]
    names[address] = (re.sub(r"\(.*", "", name), re.sub(r" \(.*", "", place).split("/")[-1])
print("finished" if done else "TIMED OUT: the numbers below are incomplete")
for (scene, core), counter in hits.items():
    got = sum(counter.values())
    print(f"\n== {scene}, core {core}: {got} of {totals.get((scene, core), 0)} samples")
    for label, part, count in (("function", 0, 9), ("line", 1, 14)):
        by = collections.Counter()
        for address, n in counter.items():
            by[names[address][part]] += n
        print("  " + label + ": " + ", ".join(f"{name} {100 * n / got:.0f}%" for name, n in by.most_common(count) if n * 100 > got))
