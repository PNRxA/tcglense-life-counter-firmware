# PlatformIO post-script: `pio run -e jc3636k718c -t merged`
#
# Builds the firmware, then writes into the build directory:
#   firmware-merged.bin  bootloader + partition table + boot_app0 + app in one
#                        image, flashable at offset 0x0
#   flash_args.json      the chip, flash mode/freq/size and offset -> image map
#
# Every offset and flag is read from the same build environment that
# `pio run -t upload` uses (FLASH_EXTRA_IMAGES, ESP32_APP_OFFSET and the
# UPLOADERFLAGS helpers), so the merged image is exactly what an upload writes.
import json
import os

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)


def _flash_settings(env):
    return {
        "chip": env.subst("$BOARD_MCU"),
        "flash_mode": env.subst("${__get_board_flash_mode(__env__)}"),
        "flash_freq": env.subst("${__get_board_f_image(__env__)}"),
        "flash_size": env.BoardConfig().get("upload.flash_size", "detect"),
    }


def _images(env):
    images = [(off, env.subst(path)) for off, path in env.get("FLASH_EXTRA_IMAGES", [])]
    images.append((env.subst("$ESP32_APP_OFFSET"), env.subst("$BUILD_DIR/${PROGNAME}.bin")))
    return sorted(images, key=lambda item: int(item[0], 16))


def _merge(target, source, env):
    settings = _flash_settings(env)
    images = _images(env)
    build_dir = env.subst("$BUILD_DIR")
    out = os.path.join(build_dir, "firmware-merged.bin")
    uploader = env.subst("$UPLOADER")
    # Platform 8.x ships esptool as a native binary; older ones as esptool.py.
    runner = [env.subst("$PYTHONEXE"), uploader] if uploader.endswith(".py") else [uploader]
    cmd = runner + [
        "--chip", settings["chip"], "merge_bin",
        "-o", out,
        "--flash_mode", settings["flash_mode"],
        "--flash_freq", settings["flash_freq"],
        "--flash_size", settings["flash_size"],
    ]
    for off, path in images:
        cmd += [off, path]
    rc = env.Execute(" ".join(f'"{c}"' for c in cmd))
    if rc:
        return rc
    with open(os.path.join(build_dir, "flash_args.json"), "w") as f:
        json.dump({**settings, "images": [{"offset": o, "path": p} for o, p in images],
                   "merged": {"offset": "0x0", "path": out}}, f, indent=2)
        f.write("\n")
    print(f"Merged image: {out}")
    return 0


env.AddCustomTarget(  # noqa: F821
    name="merged",
    dependencies=[p for _, p in _images(env)],  # noqa: F821
    actions=[_merge],
    title="Merged image",
    description="Build firmware-merged.bin (flash at 0x0) and flash_args.json",
)
