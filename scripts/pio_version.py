# PlatformIO pre-script: stamp the firmware version from the environment.
#
#   TCGD_FIRMWARE_VERSION=1.2.3 pio run -e jc3636k718c
#
# Replaces the -DTCGD_FIRMWARE_VERSION=... entry of build_flags (the value the
# counter reports to the server as `firmware` and in its User-Agent). Unset or
# empty = the default written in platformio.ini, so local builds are unchanged.
# The release workflow sets it from the release tag (leading "v" stripped).
import os
import re

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$")
FLAG = "-DTCGD_FIRMWARE_VERSION="

version = os.environ.get("TCGD_FIRMWARE_VERSION", "").strip()
if version:
    if not VERSION_RE.fullmatch(version):
        raise SystemExit(
            f"TCGD_FIRMWARE_VERSION={version!r} is not a version like 1.2.3 or 1.2.3-rc.1"
        )
    flags = [f for f in env.get("BUILD_FLAGS", []) if not f.startswith(FLAG)]  # noqa: F821
    flags.append(FLAG + '\\"' + version + '\\"')
    env.Replace(BUILD_FLAGS=flags)  # noqa: F821
    print(f"Firmware version: {version} (from TCGD_FIRMWARE_VERSION)")
