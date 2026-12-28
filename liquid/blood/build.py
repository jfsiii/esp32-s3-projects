"""Compiles the Blood liquid for the board and for this Mac.

Blood has no ESP32 target. It can write out the LLVM code it makes for 32-bit WebAssembly, though. to_c.py turns that
into C, and the chip's own compiler builds it. Nothing here is supported by Blood: a new version may need changes, so
the version is pinned.

    python3 liquid/blood/build.py            both
    python3 liquid/blood/build.py --package DIR --out DIR   some other package
"""
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys

import to_c

HERE = pathlib.Path(__file__).resolve().parent
VERSION = "0.0.24"
BLOOD = pathlib.Path.home() / f".blood/toolchains/v{VERSION}/blood"  # whatever the default is
GCC = pathlib.Path.home() / "Library/Caches/esphome/idf/tools/xtensa-esp-elf/esp-15.2.0_20251204/xtensa-esp-elf/bin"
FLAGS = ["-std=gnu17", "-O2", "-mlongcalls", "-fwrapv", "-fno-strict-aliasing", "-fno-math-errno", "-ffunction-sections",
         "-fdata-sections", "-Wall", "-Wno-unused", "-Wno-parentheses"]
MOST_STACK = 2200  # bytes, for one function
# What the code may still need when it is done, from the C library and the chip's own.
LIBRARY = re.compile(r"__(div|mul|add|sub|udiv|umod|mod|float|fix|extend|trunc|ashl|lshr|ashr|un|eq|ne|lt|gt|le|ge)\w*[sdt]i?f?[23]?$|"
                     r"mem(cpy|set|move)$|(floor|ceil|trunc|sqrt|fmin|fmax)f?$|esp_rom_printf$|abort$")


def run(*command, **options):
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)
    if done.returncode:
        sys.exit(f"{' '.join(str(part) for part in command)}\n{done.stdout}{done.stderr}")
    return done.stdout


def llvm_code(directory):
    """What Blood wrote for our code and the standard library, without its runtime."""
    return [file.read_text() for file in sorted(directory.glob("*.ll")) if re.search(r"-(const_)?shard_", file.name)]


def build_for_board(package, name, header, out, work):
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    exports = re.findall(r"^extern .*?\b(" + name + r"_\w+)\(", header.read_text(), re.M)
    # The Mac's version of the C is only for test/compare_fluid.cpp, to check the translation.
    for kind, options in {"wasm": ["--target", "wasm32-unknown-unknown", "--emit", "cdylib"], "mac": ["--emit", "cdylib"]}.items():
        run(BLOOD, "build", name, "--release", *options, "--emit-ir", "-o", work / kind, cwd=package)
        (work / f"{name}-{kind}.c").write_text(to_c.to_c(llvm_code(work / kind), exports))

    objects = []
    for source in (work / f"{name}-wasm.c", HERE / "runtime.c"):
        objects.append(work / f"{source.stem}.o")
        run(GCC / "xtensa-esp32s3-elf-gcc", *FLAGS, "-fstack-usage", "-c", source, "-o", objects[-1])
    # The liquid's task on the board has 4 KB in all, and nothing stops a function that takes more.
    for line in objects[0].with_suffix(".su").read_text().splitlines():
        function, size, _ = line.split("\t")
        if int(size) > MOST_STACK:
            sys.exit(f"{function.split(':')[-1]} needs {size} bytes of stack, over {MOST_STACK}")

    result = out / f"{name}-esp32s3.o"
    keep = [part for symbol in exports for part in ("-u", symbol)]
    run(GCC / "xtensa-esp32s3-elf-ld", "-r", "--gc-sections", *keep, *objects, "-o", result)
    needs = sorted(run(GCC / "xtensa-esp32s3-elf-nm", "-u", result).split()[1::2])
    strange = [symbol for symbol in needs if not LIBRARY.match(symbol)]
    if strange:
        sys.exit(f"the board has none of: {', '.join(strange)}")
    print(f"{result.name}: {run(GCC / 'xtensa-esp32s3-elf-size', result).splitlines()[1].split()[0]} bytes, "
          f"needs {', '.join(needs)}")
    # ESPHome links again only when a source file changes, and this one is copied into the build.
    header.write_text(header.read_text() + f"// {result.name}: {hashlib.sha256(result.read_bytes()).hexdigest()}\n")


def main():
    options = argparse.ArgumentParser()
    options.add_argument("--package", type=pathlib.Path, default=HERE)
    options.add_argument("--out", type=pathlib.Path)
    options = options.parse_args()
    package = options.package.resolve()
    out = (options.out or package / "build").resolve()
    out.mkdir(parents=True, exist_ok=True)
    if not BLOOD.exists():
        sys.exit(f"this needs Blood {VERSION} in {BLOOD.parent}")
    name = re.search(r'name: "(\w+)"', (package / "package.blood").read_text()).group(1)
    run(BLOOD, "check", ".", cwd=package)
    run(BLOOD, "build", name, "--release", "--emit", "staticlib", "--emit-header", out / f"{name}.h", "-o",
        out / f"lib{name}-mac.a", cwd=package)
    build_for_board(package, name, out / f"{name}.h", out, out / "work")


if __name__ == "__main__":
    main()
