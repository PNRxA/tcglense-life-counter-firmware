#!/usr/bin/env python3
"""Collect a built firmware into named release assets plus SHA256SUMS.

    pio run -e jc3636k718c -t merged
    python3 scripts/package_release.py --version 1.2.3 --env jc3636k718c --out dist

Reads .pio/build/<env>/flash_args.json (written by scripts/pio_merged.py) and
writes, for env <env> (jc3636k718c or ws-knob-18):

    tcglense-life-counter-<version>-<env>-full.bin        bootloader..app, flash at 0x0
    tcglense-life-counter-<version>-<env>-app.bin         firmware.bin, flash at 0x10000
    tcglense-life-counter-<version>-<env>-bootloader.bin  0x0 (ESP32-S3)
    tcglense-life-counter-<version>-<env>-partitions.bin  0x8000
    tcglense-life-counter-<version>-<env>-boot_app0.bin   0xe000
    SHA256SUMS                                            `sha256sum -c` format
                                                          (appended to, so several
                                                          envs can share one dist/)
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sys

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$")
# Offset -> asset suffix. Anything else in flash_args.json is an error, so a
# layout change can't silently ship an image without a name.
PARTS = {"0x0000": "bootloader", "0x0": "bootloader", "0x8000": "partitions", "0xe000": "boot_app0",
         "0x10000": "app"}
# What scripts/flash.sh assumes about the images it writes.
EXPECTED = {"chip": "esp32s3", "flash_mode": "dio", "flash_freq": "80m", "flash_size": "16MB"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 16), b""):
            h.update(block)
    return h.hexdigest()


def check_merged(path, app_path):
    data = open(path, "rb").read()
    app = open(app_path, "rb").read()
    problems = []
    if data[0x0] != 0xE9:
        problems.append("no ESP image magic 0xE9 at 0x0 (bootloader)")
    if data[0x8000:0x8002] != b"\xaa\x50":
        problems.append("no partition table magic AA 50 at 0x8000")
    if data[0x10000:] != app:
        problems.append("app at 0x10000 differs from firmware.bin")
    if problems:
        raise SystemExit(f"{path}: " + "; ".join(problems))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", required=True, help="e.g. 1.2.3 (no leading v)")
    ap.add_argument("--env", default="jc3636k718c")
    ap.add_argument("--build-dir", help="default: .pio/build/<env>")
    ap.add_argument("--out", default="dist")
    args = ap.parse_args(argv)

    if not VERSION_RE.fullmatch(args.version):
        ap.error(f"bad version {args.version!r}")
    build_dir = args.build_dir or os.path.join(".pio", "build", args.env)
    with open(os.path.join(build_dir, "flash_args.json")) as f:
        fa = json.load(f)
    for key, want in EXPECTED.items():
        if fa.get(key) != want:
            raise SystemExit(f"flash_args.json {key}={fa.get(key)!r}, scripts/flash.sh assumes {want!r}"
                             " -- update both together")

    os.makedirs(args.out, exist_ok=True)
    prefix = f"tcglense-life-counter-{args.version}-{args.env}"
    assets = []
    app_path = None
    for image in fa["images"]:
        name = PARTS.get(image["offset"])
        if name is None:
            raise SystemExit(f"unexpected image at {image['offset']}: {image['path']}")
        if name == "app":
            app_path = image["path"]
        assets.append((image["path"], f"{prefix}-{name}.bin"))
    if app_path is None:
        raise SystemExit("flash_args.json has no app image at 0x10000")
    check_merged(fa["merged"]["path"], app_path)
    assets.insert(0, (fa["merged"]["path"], f"{prefix}-full.bin"))

    lines = []
    for src, name in assets:
        dst = os.path.join(args.out, name)
        shutil.copyfile(src, dst)
        lines.append(f"{sha256(dst)}  {name}\n")
        print(f"{name:60} {os.path.getsize(dst):>9} bytes")
    with open(os.path.join(args.out, "SHA256SUMS"), "a") as f:
        f.writelines(lines)
    return 0


if __name__ == "__main__":
    sys.exit(main())
