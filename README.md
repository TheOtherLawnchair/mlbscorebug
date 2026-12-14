# MLB Scorebug

A standalone, ultra-minimal live MLB scoreboard bar for the **Waveshare ESP32-S3-LCD-3.16** (`820×320` landscape display). Supports all 30 MLB teams, live pitch & Statcast telemetry, kinetic minimalist game-event animations, anti-spoiler broadcast delay, postseason auto-follow, off-season Swiss desk clock, and automatic overnight OTA firmware updates.

![MLB Scorebug — Live Screens & Kinetic Animations Demo Reel](web/assets/demo-reel.gif)

*Live Inning & Statcast pitch telemetry · Full-screen team-themed Home Run & Walk-Off takeovers · Vector Strikeout (`K`/`ꓘ`) & replay review overlays · Between Innings · Post-Game · Pre-Game · Division Standings · Off-Season Desk Clock*

**One-Click Web Installer:** [https://theotherlawnchair.github.io/mlbscorebug/](https://theotherlawnchair.github.io/mlbscorebug/)

---

## Bill of Materials

- **Display Board:** Waveshare [ESP32-S3-LCD-3.16](https://www.waveshare.com/esp32-s3-lcd-3.16.htm) (ESP32-S3, 16 MB Flash, 8 MB OPI PSRAM, PCF85063 RTC, QMI8658 IMU)
- **Cable:** Low-profile 90° USB-C power/data cable (data-capable cable required for initial flashing)
- **Enclosure:** 3D-printed snap-fit case & detachable stand (STLs and parametric OpenSCAD in [`./enclosure/`](enclosure/))

---

## Quick Install (Browser — No IDE Needed)

1. Plug your Waveshare `ESP32-S3-LCD-3.16` into your computer via USB-C and open the **[Web Installer](https://theotherlawnchair.github.io/mlbscorebug/)** in **Chrome** or **Edge**.
2. Choose **Stable** (recommended) or **Beta**, click **Install MLB Scorebug**, and select your USB serial port.
3. Immediately after flashing (~45 seconds), enter your home Wi-Fi credentials directly in the browser dialog (**Improv Wi-Fi Serial**).
4. Click **Visit Device** (or scan the on-screen QR code) to pick any of the **30 MLB teams** and your timezone at `/setup`.

### Backup Wi-Fi Setup & Recovery
- If the board cannot reach Wi-Fi for 90 seconds, or if you unplug/replug power **4× rapidly** (within 6 seconds each), it launches an open `Scorebug-Setup` hotspot (`192.168.4.1`) with an on-screen QR code.
- **Double-tap** the enclosure anytime to display its local settings QR code and `.local` URL (or wake the display from Night Dim for 60 seconds).

---

## 3D-Printed Enclosure

Ready-to-slice STLs and modular parametric OpenSCAD source live in [`./enclosure/`](enclosure/):

| File | Description |
| --- | --- |
| [`enclosure/stl/front_bezel.stl`](enclosure/stl/front_bezel.stl) | Flush front bezel aligned to active LCD pixels |
| [`enclosure/stl/back_shell.stl`](enclosure/stl/back_shell.stl) | Rear shell with USB-C, switch cutouts & sliding stand slot |
| [`enclosure/stl/stand_desk_15deg.stl`](enclosure/stl/stand_desk_15deg.stl) | 15° angled desktop stand |
| [`enclosure/stl/stand_shelf_5deg.stl`](enclosure/stl/stand_shelf_5deg.stl) | 5° upright shelf stand |
| [`enclosure/stl/snap_fit_test.stl`](enclosure/stl/snap_fit_test.stl) | Quick 10-minute snap tolerance calibration clip |

**Recommended Print Settings:** Matte PLA · `0.2 mm` layer height · **Zero supports** · 3 walls · 15% gyroid infill.

---

## Remote Troubleshooting & Serial Console

Connect via USB-C in Chrome/Edge, click **Install → Logs & Console** on the Web Installer, and type:

- `STATUS` — Firmware version, OTA channel, active partition, Wi-Fi RSSI, IP, team, timezone, memory, uptime, and MLB API health
- `SET_TEAM <id>` — Switch club immediately (e.g., `SET_TEAM 147` for NYY, `SET_TEAM 137` for SFG)
- `SET_TZ <posix>` — Update POSIX timezone string (e.g., `SET_TZ EST5EDT,M3.2.0,M11.1.0`)
- `SET_CHANNEL <beta|stable>` — Switch OTA update channel
- `FORCE_OTA` — Check the OTA manifest and install immediately if newer
- `RESET_WIFI` — Clear saved Wi-Fi credentials and enter setup mode
- `REBOOT` — Clean software restart

**On-Screen Diagnostic Codes** (shown subtly after >3 minutes of persistent failure):
`ERR-WIFI` (router/password) · `ERR-DNS` (no internet/DNS) · `ERR-TIME` (NTP blocked) · `ERR-API` (MLB Stats API unreachable).

---

## Local Development

Requires [PlatformIO](https://platformio.org/):

```bash
# 1. Copy example credentials for local pre-seeded builds (ignored by Git)
cp src/secrets.example.h src/secrets.h

# 2. Build universal release (compiles cleanly without src/secrets.h)
pio run -e universal_release

# 3. Flash a local pre-seeded environment
pio run -e me_nyy_pt -t upload

# 4. Assemble a local Web Installer + OTA preview in ./_site/
./tools/release.sh beta 1.0.0-beta.1
python3 -m http.server 8000 --directory _site
```

---

## Release Cheat Sheet (Automated GitHub Actions)

Git tags automatically compile `[env:universal_release]`, package both `scorebug-<channel>-merged.bin` (`0x0` USB) and `scorebug-<channel>-app.bin` (OTA + SHA-256), publish the GitHub Release, and update GitHub Pages while preserving both channels:

```bash
# Publish a Beta release (updates beta channel + GitHub Pre-Release)
git tag v1.0.1-beta.1 && git push origin v1.0.1-beta.1

# Promote / publish a Stable release (updates stable channel + Latest GitHub Release)
git tag v1.0.1 && git push origin v1.0.1
```

---

*Built by [TheOtherLawnchair](https://github.com/TheOtherLawnchair).*
