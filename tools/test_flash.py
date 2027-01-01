#!/usr/bin/env python3
"""Tests for scripts/flash.sh that need no hardware (its --dry-run path).

    python3 -m unittest tools/test_flash.py -v      (stdlib + bash)
"""
import hashlib
import json
import os
import re
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLASH = os.path.join(ROOT, "scripts", "flash.sh")
FLASH_ARGS = os.path.join(ROOT, ".pio", "build", "jc3636k718c", "flash_args.json")


def full_image():
    # Shaped like esptool merge_bin output for the ESP32-S3: bootloader at 0x0,
    # partition table at 0x8000, app at 0x10000.
    img = bytearray(b"\xff" * 0x10100)
    img[0x0] = 0xE9
    img[0x8000:0x8002] = b"\xaa\x50"
    img[0x10000] = 0xE9
    return bytes(img)


def app_image():
    return b"\xe9" + bytes(range(256)) * 160  # > 0x8000 bytes, no partition table magic there


class FlashScriptTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.devs = os.path.join(self.dir, "dev")
        os.mkdir(self.devs)
        self.full = self._write("tcglense-life-counter-1.2.3-jc3636k718c-full.bin", full_image())
        self.app = self._write("tcglense-life-counter-1.2.3-jc3636k718c-app.bin", app_image())
        self._sums({os.path.basename(p): p for p in (self.full, self.app)})

    def tearDown(self):
        self.tmp.cleanup()

    def _write(self, name, data):
        path = os.path.join(self.dir, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def _sums(self, entries, path=None):
        lines = []
        for name, src in entries.items():
            with open(src, "rb") as f:
                lines.append(f"{hashlib.sha256(f.read()).hexdigest()}  {name}\n")
        with open(path or os.path.join(self.dir, "SHA256SUMS"), "w") as f:
            f.writelines(lines)

    def run_flash(self, *args, path=None):
        env = dict(os.environ, TCGD_FLASH_DEV_DIR=self.devs)
        if path:
            env["PATH"] = path
        return subprocess.run(["bash", FLASH, *args], capture_output=True, text=True,
                              env=env, stdin=subprocess.DEVNULL, timeout=60)

    def esptool_lines(self, out):
        return [line for line in out.splitlines() if line.startswith("+ ")]

    def test_help(self):
        r = self.run_flash("--help")
        self.assertEqual(r.returncode, 0)
        self.assertIn("--board", r.stdout)
        self.assertIn("--dry-run", r.stdout)

    def test_bad_arguments(self):
        for args in (["--bogus"], ["--port"], ["--version", "v1;rm -rf /"],
                     ["--file", "x", "--build"], ["--app-only", "--erase", "--file", "x"],
                     ["--baud", "fast"], ["--board", "atom"]):
            r = self.run_flash(*args)
            self.assertEqual(r.returncode, 1, args)
            self.assertIn("flash.sh: error:", r.stderr, args)

    def test_dry_run_full_image_verified(self):
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("checksum OK", r.stderr)
        self.assertIn("NEVER run on real hardware", r.stderr)
        (cmd,) = self.esptool_lines(r.stdout)
        self.assertRegex(cmd, r"--chip esp32s3 --port /dev/fake0 --baud 460800 ")
        self.assertRegex(cmd, r"write_flash -z --flash_mode dio --flash_freq 80m --flash_size 16MB "
                              r"0x0 \S*-jc3636k718c-full\.bin$")

    def test_dry_run_erase_then_write(self):
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run", "--erase")
        self.assertEqual(r.returncode, 0, r.stderr)
        erase, write = self.esptool_lines(r.stdout)
        self.assertTrue(erase.endswith(" erase_flash"))
        self.assertIn(" write_flash ", write)

    def test_dry_run_app_only(self):
        r = self.run_flash("--file", self.app, "--port", "/dev/fake0", "--dry-run", "--app-only")
        self.assertEqual(r.returncode, 0, r.stderr)
        (cmd,) = self.esptool_lines(r.stdout)
        self.assertRegex(cmd, r" 0x10000 \S*-jc3636k718c-app\.bin$")

    def test_wrong_image_kind_refused(self):
        r = self.run_flash("--file", self.app, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 1)
        self.assertIn("not a full image", r.stderr)
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run", "--app-only")
        self.assertEqual(r.returncode, 1)
        self.assertIn("not an app image", r.stderr)

    def test_checksum_mismatch_refused(self):
        with open(self.full, "r+b") as f:
            f.seek(0x10050)
            f.write(b"\x00")
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 1)
        self.assertIn("checksum mismatch", r.stderr)
        self.assertEqual(self.esptool_lines(r.stdout), [])

    def test_missing_entry_refused(self):
        self._sums({os.path.basename(self.app): self.app})
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no entry for", r.stderr)

    def test_explicit_sums_file(self):
        sums = os.path.join(self.dir, "other.sums")
        self._sums({os.path.basename(self.full): self.full}, sums)
        os.remove(os.path.join(self.dir, "SHA256SUMS"))
        r = self.run_flash("--file", self.full, "--sums", sums, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("checksum OK", r.stderr)
        r = self.run_flash("--file", self.full, "--sums", sums + ".missing", "--port", "/dev/fake0",
                           "--dry-run")
        self.assertEqual(r.returncode, 1)

    def test_no_sums_warns_but_flashes(self):
        os.remove(os.path.join(self.dir, "SHA256SUMS"))
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("NOT verified", r.stderr)

    def test_port_autodetect(self):
        r = self.run_flash("--file", self.full, "--dry-run")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no serial port found", r.stderr)
        open(os.path.join(self.devs, "ttyUSB0"), "w").close()
        r = self.run_flash("--file", self.full, "--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f"--port {self.devs}/ttyUSB0 ", self.esptool_lines(r.stdout)[0])
        open(os.path.join(self.devs, "cu.wchusbserial1420"), "w").close()
        r = self.run_flash("--file", self.full, "--dry-run")
        self.assertEqual(r.returncode, 1)
        self.assertIn("several serial ports", r.stderr)

    def test_confirmation_needs_terminal_or_yes(self):
        # A stand-in esptool that must never run: the script stops at the prompt.
        bin_dir = os.path.join(self.dir, "bin")
        os.mkdir(bin_dir)
        marker = os.path.join(self.dir, "esptool-ran")
        fake = os.path.join(bin_dir, "esptool.py")
        with open(fake, "w") as f:
            f.write(f"#!/bin/sh\ntouch '{marker}'\n")
        os.chmod(fake, 0o755)
        r = self.run_flash("--file", self.full, "--port", "/dev/fake0",
                           path=bin_dir + os.pathsep + os.environ["PATH"])
        self.assertEqual(r.returncode, 1)
        self.assertIn("pass --yes", r.stderr)
        self.assertFalse(os.path.exists(marker))

    def test_build_uses_board_env(self):
        r = self.run_flash("--build", "--board", "jc3636k718c", "--port", "/dev/fake0", "--dry-run",
                           path=os.path.join(self.dir, "nopio") + os.pathsep + os.environ["PATH"])
        if r.returncode == 1 and "needs PlatformIO" in r.stderr:
            self.skipTest("pio not on PATH")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("pio run -e jc3636k718c -t upload --upload-port /dev/fake0", r.stdout)

    def test_removed_board_refused(self):
        for source in (["--version", "v0.6.0"], ["--file", self.full], ["--build"]):
            r = self.run_flash(*source, "--board", "ws-knob-18", "--port", "/dev/fake0", "--dry-run")
            self.assertEqual(r.returncode, 1, source)
            self.assertIn("(ws-knob-18) was removed", r.stderr, source)
            self.assertIn("v0.6.0", r.stderr, source)
            self.assertEqual(self.esptool_lines(r.stdout), [], source)

    @unittest.skipUnless(os.path.exists(FLASH_ARGS), "run `pio run -e jc3636k718c -t merged` first")
    def test_constants_match_build(self):
        with open(FLASH_ARGS) as f:
            fa = json.load(f)
        with open(FLASH) as f:
            script = f.read()

        def const(name):
            return re.search(rf"^{name}=(\S+)$", script, re.M).group(1)

        self.assertEqual(const("CHIP"), fa["chip"])
        self.assertEqual(const("FLASH_MODE"), fa["flash_mode"])
        self.assertEqual(const("FLASH_FREQ"), fa["flash_freq"])
        self.assertEqual(const("FLASH_SIZE"), fa["flash_size"])
        self.assertEqual(const("FULL_OFFSET"), fa["merged"]["offset"])
        app = [i["offset"] for i in fa["images"] if i["path"].endswith("firmware.bin")]
        self.assertEqual([const("APP_OFFSET")], app)


if __name__ == "__main__":
    unittest.main()
