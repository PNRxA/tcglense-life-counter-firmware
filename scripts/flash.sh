#!/usr/bin/env bash
# Flash the TCGLense life-counter firmware onto a Guition JC3636K718C.
# Run with --help for usage. Untested on a real device -- see docs/development.md.
set -euo pipefail

REPO="${TCGD_FLASH_REPO:-PNRxA/tcglense-life-counter-firmware}"
DEV_DIR="${TCGD_FLASH_DEV_DIR:-/dev}" # test hook: where to look for serial ports
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"

# Must match the release images (scripts/package_release.py checks the build
# still produces these; they come from platformio.ini's esp32s3_common section).
CHIP=esp32s3
FLASH_MODE=dio
FLASH_FREQ=80m
FLASH_SIZE=16MB
FULL_OFFSET=0x0
APP_OFFSET=0x10000
BOARDS="jc3636k718c"
VERSION_RE='^v?[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$'

usage() {
  cat <<EOF
Usage: scripts/flash.sh [source] [options]

Flash the TCGLense life-counter firmware over the board's USB-C port.

Source (pick one; default: --version latest):
  --version <tag|latest>  download the release image and SHA256SUMS from
                          github.com/$REPO and verify the checksum
  --file <path>           flash a local image (the -<board>-full.bin, or the
                          -<board>-app.bin with --app-only); verified against a
                          SHA256SUMS next to it (or --sums) when there is one
  --build                 build from source with PlatformIO and upload
                          (pio run -e <board> -t upload)

Options:
  --board <b>    which release image / PlatformIO env; jc3636k718c (the
                 default) is the only one.
  --app-only     write only the app at $APP_OFFSET (the -<board>-app.bin). Keeps
                 Wi-Fi and pairing. Only for a device already running this
                 firmware (same partition table). Not with --erase or --build.
  --erase        erase the whole flash first (Wi-Fi, server and pairing go)
  --port <dev>   serial port (default: auto-detect; refuses if several)
  --baud <rate>  upload speed for esptool (default 460800; try 115200 if it
                 fails). --build uses platformio.ini's upload_speed instead.
  --sums <path>  checksum file for --file (default: SHA256SUMS beside it)
  --monitor      open the serial monitor (115200) afterwards
  --yes, -y      don't ask for confirmation
  --dry-run      do everything except flashing: print the esptool command(s)
  -h, --help     this help

What survives a flash (partition table default_16MB.csv: nvs 0x9000-0xDFFF
holds Wi-Fi, the server URL and the pairing token):
  full image (default)  the image covers 0x0-end of app, gaps filled with 0xFF,
                        so it OVERWRITES NVS: Wi-Fi and pairing are wiped and
                        the counter starts its setup hotspot again.
  --app-only            NVS untouched; settings and pairing are kept.
  --build               PlatformIO writes bootloader, partitions, boot_app0 and
                        app separately, so NVS is untouched (unless --erase).
  --erase               everything is wiped, whatever the source.

The ESP32-S3's own USB port is used (no USB-UART chip). If esptool can't
connect, hold the board's BOOT button (if it has one) while plugging in.
EOF
}

die() {
  echo "flash.sh: error: $*" >&2
  exit 1
}
note() { echo "flash.sh: $*" >&2; }

# ---- arguments ---------------------------------------------------------------
SRC=""
BOARD=jc3636k718c
VERSION=""
FILE=""
SUMS=""
PORT=""
BAUD=460800
APP_ONLY=0
ERASE=0
MONITOR=0
YES=0
DRY_RUN=0

set_src() {
  [[ -z "$SRC" || "$SRC" == "$1" ]] || die "--version, --file and --build are mutually exclusive"
  SRC="$1"
}
need_arg() { [[ $# -ge 2 && -n "$2" && "$2" != --* ]] || die "$1 needs a value"; }

while [[ $# -gt 0 ]]; do
  case "$1" in
  --version)
    need_arg "$@"
    set_src version
    VERSION="$2"
    shift 2
    ;;
  --board)
    need_arg "$@"
    BOARD="$2"
    shift 2
    ;;
  --file)
    need_arg "$@"
    set_src file
    FILE="$2"
    shift 2
    ;;
  --build)
    set_src build
    shift
    ;;
  --sums)
    need_arg "$@"
    SUMS="$2"
    shift 2
    ;;
  --port)
    need_arg "$@"
    PORT="$2"
    shift 2
    ;;
  --baud)
    need_arg "$@"
    BAUD="$2"
    shift 2
    ;;
  --app-only)
    APP_ONLY=1
    shift
    ;;
  --erase)
    ERASE=1
    shift
    ;;
  --monitor)
    MONITOR=1
    shift
    ;;
  --yes | -y)
    YES=1
    shift
    ;;
  --dry-run)
    DRY_RUN=1
    shift
    ;;
  -h | --help)
    usage
    exit 0
    ;;
  *) die "unknown argument: $1 (see --help)" ;;
  esac
done

if [[ -z "$SRC" ]]; then
  SRC=version
  VERSION=latest
fi
[[ "$BAUD" =~ ^[0-9]+$ ]] || die "--baud must be a number, got '$BAUD'"
if [[ "$BOARD" == ws-knob-18 ]]; then
  die "support for the Waveshare board (ws-knob-18) was removed. v0.6.0 is the last release
  with images for it; to flash one, check out the v0.6.0 tag and use its scripts/flash.sh:
  scripts/flash.sh --board ws-knob-18 --version v0.6.0"
fi
[[ " $BOARDS " == *" $BOARD "* ]] || die "--board must be one of: $BOARDS (got '$BOARD')"
if [[ "$SRC" == version && "$VERSION" != latest && ! "$VERSION" =~ $VERSION_RE ]]; then
  die "--version must be 'latest' or a tag like v1.2.3, got '$VERSION'"
fi
[[ -z "$SUMS" || "$SRC" == file ]] || die "--sums only goes with --file"
if [[ $APP_ONLY -eq 1 ]]; then
  [[ $ERASE -eq 0 ]] || die "--app-only with --erase would leave no bootloader; drop one of them"
  [[ "$SRC" != build ]] || die "--build already keeps settings; --app-only is for release images"
fi

# ---- helpers -----------------------------------------------------------------
TMP=""
cleanup() { if [[ -n "$TMP" ]]; then rm -rf "$TMP"; fi; }
trap cleanup EXIT

detect_port() {
  local candidates=() pattern dev
  shopt -s nullglob
  for pattern in 'ttyUSB*' 'ttyACM*' 'cu.usbserial*' 'cu.wchusbserial*' 'cu.SLAB_USBtoUART*' 'cu.usbmodem*'; do
    for dev in "$DEV_DIR"/$pattern; do candidates+=("$dev"); done
  done
  shopt -u nullglob
  if [[ ${#candidates[@]} -eq 0 ]]; then
    die "no serial port found (looked for ttyUSB*, ttyACM*, cu.usbserial*, cu.wchusbserial*,
  cu.SLAB_USBtoUART*, cu.usbmodem* in $DEV_DIR). Is the board plugged in over USB-C with a
  data cable? Pass --port <device> to choose one."
  fi
  if [[ ${#candidates[@]} -gt 1 ]]; then
    die "several serial ports found; pick one with --port:$(printf '\n  %s' "${candidates[@]}")"
  fi
  PORT="${candidates[0]}"
  note "using serial port $PORT"
}

# PlatformIO's bundled esptool.py needs a Python with pyserial: PlatformIO's
# own (its installer's penv, or the Python next to a pip-installed `pio`).
python_with_pyserial() {
  local py candidates=("$HOME/.platformio/penv/bin/python")
  if command -v pio >/dev/null 2>&1; then candidates+=("$(dirname "$(command -v pio)")/python"); fi
  candidates+=(python3)
  for py in "${candidates[@]}"; do
    if command -v "$py" >/dev/null 2>&1 && "$py" -c 'import serial' >/dev/null 2>&1; then
      echo "$py"
      return 0
    fi
  done
  return 1
}

# Sets ESPTOOL to the esptool invocation (an array of words).
ESPTOOL=()
find_esptool() {
  local pio_tool="$HOME/.platformio/packages/tool-esptoolpy/esptool.py"
  local py
  if command -v esptool.py >/dev/null 2>&1; then
    ESPTOOL=(esptool.py)
  elif command -v esptool >/dev/null 2>&1; then
    ESPTOOL=(esptool)
  elif command -v python3 >/dev/null 2>&1 && python3 -c 'import esptool' >/dev/null 2>&1; then
    ESPTOOL=(python3 -m esptool)
  elif [[ -f "$pio_tool" ]] && py="$(python_with_pyserial)"; then
    ESPTOOL=("$py" "$pio_tool")
  elif [[ $DRY_RUN -eq 1 ]]; then
    note "esptool not found (fine for --dry-run); showing the command as esptool.py"
    ESPTOOL=(esptool.py)
  else
    die "esptool not found. Install it with:  pip install esptool
  (or install PlatformIO, whose bundled copy this script also finds)"
  fi
}

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | cut -d' ' -f1
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | cut -d' ' -f1
  else
    die "need sha256sum or shasum to verify the download"
  fi
}

# verify <image> <SHA256SUMS>: the image's basename must be listed, and match.
verify() {
  local image="$1" sums="$2" name want got
  name="$(basename "$image")"
  want="$(awk -v n="$name" '{ f = $2; sub(/^\*/, "", f) } f == n { print $1; exit }' "$sums")"
  [[ -n "$want" ]] || die "$(basename "$sums") has no entry for $name -- refusing to flash"
  got="$(sha256_of "$image")"
  if [[ "$got" != "$want" ]]; then
    die "checksum mismatch for $name -- refusing to flash
  expected $want
  got      $got"
  fi
  note "checksum OK: $name ($got)"
}

byte_at() { od -An -tx1 -j "$2" -N1 "$1" | tr -d ' \n'; }

# Catch the wrong file before it is written. On the ESP32-S3 the bootloader
# sits at 0x0, so both kinds start with the ESP image magic 0xE9; a full image
# also has the partition table magic AA 50 at 0x8000, an app image doesn't.
has_partition_table() { [[ "$(byte_at "$1" 32768)$(byte_at "$1" 32769)" == aa50 ]]; }
check_image() {
  local image="$1"
  [[ -f "$image" ]] || die "no such file: $image"
  [[ "$(byte_at "$image" 0)" == e9 ]] || die "$image is not an ESP32 image (no 0xE9 at offset 0)"
  if [[ $APP_ONLY -eq 1 ]]; then
    ! has_partition_table "$image" ||
      die "$image is not an app image (it has a partition table at 0x8000). --app-only takes the -$BOARD-app.bin"
  else
    has_partition_table "$image" ||
      die "$image is not a full image (no partition table at 0x8000). Use the -$BOARD-full.bin, or --app-only for an -$BOARD-app.bin"
  fi
}

download_release() {
  local tag="$VERSION" ver kind name base
  kind=full
  [[ $APP_ONLY -eq 0 ]] || kind=app
  TMP="$(mktemp -d)"
  if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
    if [[ "$tag" == latest ]]; then
      tag="$(gh release view -R "$REPO" --json tagName -q .tagName)" ||
        die "could not find the latest release of $REPO with gh"
    fi
    [[ "$tag" =~ $VERSION_RE ]] || die "unexpected release tag '$tag'"
    ver="${tag#v}"
    name="tcglense-life-counter-$ver-$BOARD-$kind.bin"
    note "downloading $name from $REPO release $tag (gh)"
    gh release download "$tag" -R "$REPO" -D "$TMP" -p "$name" -p SHA256SUMS ||
      die "gh could not download $name / SHA256SUMS from release $tag of $REPO"
  else
    command -v curl >/dev/null 2>&1 || die "need gh or curl to download a release"
    note "gh is not installed or not logged in; trying anonymous download with curl"
    note "(works only while $REPO is public -- for a private repo: install gh, run 'gh auth login')"
    if [[ "$tag" == latest ]]; then
      tag="$(curl -fsSL "https://api.github.com/repos/$REPO/releases/latest" |
        sed -n 's/^[[:space:]]*"tag_name":[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)" || true
      [[ -n "$tag" ]] || die "could not read the latest release of $REPO anonymously.
  The repository may be private (GitHub then answers 404): install the GitHub CLI and run
  'gh auth login', or download the -$BOARD-full.bin and SHA256SUMS yourself and use --file."
    fi
    [[ "$tag" =~ $VERSION_RE ]] || die "unexpected release tag '$tag'"
    ver="${tag#v}"
    name="tcglense-life-counter-$ver-$BOARD-$kind.bin"
    base="https://github.com/$REPO/releases/download/$tag"
    note "downloading $name from $REPO release $tag (curl)"
    if ! curl -fL --retry 2 -o "$TMP/$name" "$base/$name" ||
      ! curl -fsSL --retry 2 -o "$TMP/SHA256SUMS" "$base/SHA256SUMS"; then
      die "download failed. If $REPO is private, use gh ('gh auth login') or --file."
    fi
  fi
  IMAGE="$TMP/$name"
  verify "$IMAGE" "$TMP/SHA256SUMS"
}

run() {
  printf '+'
  printf ' %q' "$@"
  printf '\n'
  if [[ $DRY_RUN -eq 0 ]]; then "$@"; fi
}

warn_and_confirm() {
  local what="$1"
  cat >&2 <<EOF

  ==================================================================
    This firmware has NEVER run on real hardware. Work through
    docs/power-on-checklist.md before trusting it.
  ==================================================================

  About to: $what
  Board:    $BOARD
  Port:     $PORT
EOF
  if [[ $ERASE -eq 1 ]]; then
    echo "  Erase:    the whole flash first -- Wi-Fi, server URL and pairing are wiped" >&2
  elif [[ "$SRC" != build && $APP_ONLY -eq 0 ]]; then
    echo "  Note:     the full image overwrites NVS -- Wi-Fi and pairing are wiped" >&2
  fi
  echo >&2
  if [[ $DRY_RUN -eq 1 || $YES -eq 1 ]]; then return 0; fi
  [[ -t 0 ]] || die "not a terminal, so cannot ask for confirmation; pass --yes"
  local answer
  read -r -p "Flash $BOARD on $PORT now? [y/N] " answer
  [[ "$answer" =~ ^[Yy]([Ee][Ss])?$ ]] || die "cancelled"
}

open_monitor() {
  [[ $MONITOR -eq 1 ]] || return 0
  if command -v pio >/dev/null 2>&1; then
    run pio device monitor -p "$PORT" -b 115200
  elif command -v python3 >/dev/null 2>&1 && python3 -c 'import serial.tools.miniterm' >/dev/null 2>&1; then
    run python3 -m serial.tools.miniterm "$PORT" 115200
  else
    note "no serial monitor found (install PlatformIO or pyserial); open $PORT at 115200 baud yourself"
  fi
}

# ---- main --------------------------------------------------------------------
[[ -n "$PORT" ]] || detect_port

if [[ "$SRC" == build ]]; then
  command -v pio >/dev/null 2>&1 || die "--build needs PlatformIO: pip install platformio==6.2.0"
  warn_and_confirm "build env '$BOARD' from $PROJECT_DIR and upload it with PlatformIO"
  cd "$PROJECT_DIR"
  if [[ $ERASE -eq 1 ]]; then run pio run -e "$BOARD" -t erase --upload-port "$PORT"; fi
  run pio run -e "$BOARD" -t upload --upload-port "$PORT"
  open_monitor
  exit 0
fi

IMAGE=""
if [[ "$SRC" == file ]]; then
  IMAGE="$FILE"
  [[ -f "$IMAGE" ]] || die "no such file: $IMAGE"
  if [[ -n "$SUMS" ]]; then
    [[ -f "$SUMS" ]] || die "no such checksum file: $SUMS"
    verify "$IMAGE" "$SUMS"
  elif [[ -f "$(dirname "$IMAGE")/SHA256SUMS" ]]; then
    verify "$IMAGE" "$(dirname "$IMAGE")/SHA256SUMS"
  else
    note "no SHA256SUMS beside $IMAGE -- checksum NOT verified"
  fi
else
  download_release
fi
check_image "$IMAGE"
find_esptool

OFFSET=$FULL_OFFSET
[[ $APP_ONLY -eq 0 ]] || OFFSET=$APP_OFFSET
warn_and_confirm "write $(basename "$IMAGE") at $OFFSET"

BASE=("${ESPTOOL[@]}" --chip "$CHIP" --port "$PORT" --baud "$BAUD")
if [[ $ERASE -eq 1 ]]; then run "${BASE[@]}" erase_flash; fi
if ! run "${BASE[@]}" --before default_reset --after hard_reset write_flash -z \
  --flash_mode "$FLASH_MODE" --flash_freq "$FLASH_FREQ" --flash_size "$FLASH_SIZE" \
  "$OFFSET" "$IMAGE"; then
  die "esptool failed. Check the USB-C cable (data, not charge-only) and --port, make sure
  nothing else (a serial monitor) holds the port, retry with --baud 115200, or put the
  board in download mode by hand (hold BOOT while plugging in, if it has one)."
fi
if [[ $DRY_RUN -eq 1 ]]; then
  note "dry run: nothing was written"
else
  note "done."
fi
open_monitor
