#!/usr/bin/env bash
set -euo pipefail

# Locally compiles [env:universal_release], packages BOTH distinct binaries:
#   1. scorebug-<channel>-merged.bin (offset 0x0 — USB / ESP Web Tools ONLY)
#   2. scorebug-<channel>-app.bin    (app-only   — HTTPS OTA ONLY)
# and assembles a complete local preview in ./_site/ for testing in Chrome at http://localhost:8000.
#
# Usage:
#   ./tools/release.sh [channel] [version]
#
# Examples:
#   ./tools/release.sh beta 1.0.0-beta.1
#   ./tools/release.sh stable 1.0.0

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PIO="${PIO_BIN:-$HOME/.local/bin/pio}"
PAGES_BASE="https://theotherlawnchair.github.io/mlbscorebug"

if ! command -v "$PIO" >/dev/null 2>&1; then
    PIO="$(command -v pio || true)"
    if [[ -z "$PIO" ]]; then
        echo "ERROR: PlatformIO CLI (pio) not found."
        exit 1
    fi
fi

CHANNEL="${1:-beta}"
if [[ "$CHANNEL" != "beta" && "$CHANNEL" != "stable" ]]; then
    echo "ERROR: channel must be 'beta' or 'stable'"
    exit 1
fi

DEFAULT_VER="$(grep -E 'FW_VERSION=\\' "$ROOT_DIR/platformio.ini" | sed -E 's/.*FW_VERSION=\\"([^\\"]+)\\".*/\1/' | head -n 1)"
VERSION="${2:-$DEFAULT_VER}"
VERSION="${VERSION#v}"

echo "==> Building [env:universal_release] (v${VERSION}, channel=${CHANNEL})..."
(cd "$ROOT_DIR" && "$PIO" run -e universal_release)

BUILD_DIR="$ROOT_DIR/.pio/build/universal_release"
SITE_DIR="$ROOT_DIR/_site"
mkdir -p "$SITE_DIR/manifests" "$SITE_DIR/firmware" "$SITE_DIR/ota" "$SITE_DIR/stl"

cp -r "$ROOT_DIR/web/"* "$SITE_DIR/"
cp "$ROOT_DIR/enclosure/stl/"*.stl "$SITE_DIR/stl/"

APP_BIN="$SITE_DIR/ota/scorebug-${CHANNEL}-app.bin"
MERGED_BIN="$SITE_DIR/firmware/scorebug-${CHANNEL}-merged.bin"

# 1. App-only OTA binary
cp "$BUILD_DIR/firmware.bin" "$APP_BIN"

# 2. Merged 0x0 USB flashing binary
BOOT_APP0="$(find "$HOME/.platformio/packages" -path '*framework-arduinoespressif32*/tools/partitions/boot_app0.bin' | head -n 1)"
ESPTOOL_BIN="$HOME/.platformio/penv/bin/esptool"
if [[ ! -x "$ESPTOOL_BIN" ]]; then
    ESPTOOL_BIN="$(command -v esptool || command -v esptool.py || true)"
fi
if [[ -z "$BOOT_APP0" || -z "$ESPTOOL_BIN" ]]; then
    echo "ERROR: Could not locate boot_app0.bin or esptool in ~/.platformio"
    exit 1
fi

echo "==> Merging full-flash 0x0 image via esptool..."
"$ESPTOOL_BIN" --chip esp32s3 merge-bin \
    -o "$MERGED_BIN" \
    --flash-mode dio \
    --flash-freq 80m \
    --flash-size 16MB \
    0x0 "$BUILD_DIR/bootloader.bin" \
    0x8000 "$BUILD_DIR/partitions.bin" \
    0xe000 "$BOOT_APP0" \
    0x20000 "$BUILD_DIR/firmware.bin"

SHA256="$(shasum -a 256 "$APP_BIN" | awk '{print $1}')"
APP_BYTES="$(wc -c < "$APP_BIN" | tr -d ' ')"
MERGED_BYTES="$(wc -c < "$MERGED_BIN" | tr -d ' ')"

cat > "$SITE_DIR/ota/${CHANNEL}.json" <<EOF
{
  "version": "${VERSION}",
  "channel": "${CHANNEL}",
  "url": "${PAGES_BASE}/ota/scorebug-${CHANNEL}-app.bin",
  "sha256": "${SHA256}"
}
EOF

if [[ "$CHANNEL" == "beta" ]]; then
    TITLE="MLB Scorebug (Beta)"
else
    TITLE="MLB Scorebug"
fi

cat > "$SITE_DIR/manifests/manifest-${CHANNEL}.json" <<EOF
{
  "name": "${TITLE}",
  "version": "${VERSION}",
  "new_install_prompt_erase": true,
  "improv": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
        {
          "path": "../firmware/scorebug-${CHANNEL}-merged.bin",
          "offset": 0
        }
      ]
    }
  ]
}
EOF

echo ""
echo "============================================================"
echo "  Local preview _site/ assembled for v${VERSION} (${CHANNEL})"
echo "============================================================"
echo "  USB Merged (0x0) : $MERGED_BIN ($MERGED_BYTES bytes)"
echo "  OTA App-Only     : $APP_BIN ($APP_BYTES bytes)"
echo "  OTA SHA-256      : $SHA256"
echo "  OTA Manifest     : $SITE_DIR/ota/${CHANNEL}.json"
echo "  Web Manifest     : $SITE_DIR/manifests/manifest-${CHANNEL}.json"
echo ""
echo "Preview locally in Chrome:"
echo "  python3 -m http.server 8000 --directory _site"
echo "  open http://localhost:8000"
