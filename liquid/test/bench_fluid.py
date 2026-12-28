"""Builds and flashes fluid_bench.yaml, and prints how long each stage takes in C++ and in Blood.

uv run python liquid/test/bench_fluid.py [port]
"""
import pathlib
import re
import subprocess
import sys
import time

import serial

ROOT = pathlib.Path(__file__).parent.parent
PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem2101"
for command in (["compile"], ["upload", "--device", PORT]):
    done = subprocess.run(["uv", "run", "esphome", command[0], "fluid_bench.yaml", *command[1:]], cwd=ROOT,
                          capture_output=True, text=True)
    if done.returncode:
        sys.exit("\n".join(line[:250] for line in (done.stdout + done.stderr).splitlines() if "rror" in line)[-3000:])

board = serial.Serial(PORT, 115200, timeout=0.2)
board.dtr, board.rts = False, True
time.sleep(0.15)
board.rts = False
text, end = "", time.time() + 90
while time.time() < end and "BENCH done" not in text:
    try:
        text += board.read(4096).decode(errors="replace")
    except serial.SerialException:  # the port goes away for a moment on reset
        time.sleep(0.3)
        try:
            board = serial.Serial(PORT, 115200, timeout=0.2)
        except serial.SerialException:
            pass
if "BENCH done" not in text:
    sys.exit("the board didn't finish:\n" + text[-1500:])

times = {}
for version, scene, stages in re.findall(r"BENCH (\S+)\s+(\w+)\s+(step .*?) ms", text):
    for stage, value in re.findall(r"(\w+) ([\d.]+)", stages):
        times.setdefault((scene, stage), {}).setdefault(version, []).append(float(value))
print(f"{'':16}{'C++ ms':>9}{'Blood ms':>10}")
for (scene, stage), found in times.items():
    cpp, blood = min(found["C++"]), min(found["Blood"])
    spread = max(max(v) / min(v) - 1 for v in found.values())
    print(f"{scene:8}{stage:8}{cpp:9.2f}{blood:10.2f}{100 * (blood / cpp - 1):+7.0f}%   runs within {100 * spread:.0f}%")
print("\n".join(line for line in re.findall(r"BENCH (.*sum.*|stack.*)", text) if not line.startswith(("C++", "Blood"))))
