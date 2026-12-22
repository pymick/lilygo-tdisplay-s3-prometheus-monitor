# Changelog

All notable changes to the firmware. Versions follow `FW_VERSION` in
`settings.h`; each release on GitHub is tagged `v<version>`.

## 1.11.0-rc.1 - 2026-12-22

**Pre-release**, to test the new release process. Displays don't find it:
*Check for updates* keeps offering the latest release. Installed by hand,
its own update check says "not signed" until 1.11.0 is out.

- **Security: updates are signed.** The display only installs an update
  whose description is signed with the project's key. That key never
  touches GitHub: whoever got hold of the GitHub account, the release
  workflow or the update page still couldn't make a display install
  anything. Before switching, the display checks the download against the
  signed SHA-256 (until now: size and MD5).
- **A new version has to show it works** before the display keeps it: back
  on Wi-Fi, Prometheus answers (if it did before the update) and a check for
  updates works, so it can always be updated again. If it doesn't manage
  that within 5 minutes, crashes, or hangs for a minute, the display goes
  back to the version before, and the settings page says so. Until now,
  30 seconds on Wi-Fi were enough. A restart in that first minute (saving
  settings, `reboot`) also goes back, and no other update can be installed
  on top meanwhile.
- The *What is new* link on the settings page only ever points to GitHub.
- Each release lists `SHA256SUMS` for its files, and its build can be
  traced to this repository with `gh attestation verify`. A release only
  appears once it is signed.
- Updating from 1.10.x works as always: **Check for updates** on the
  settings page. That one update is still checked the old way; every update
  after it has to be signed.

## 1.10.1 - 2026-12-19

- **Security:** the display limits each answer from Prometheus to 256 KiB
  and 5 seconds. A broken or hostile server can no longer stall it or fill
  its memory; the display marks it offline and checks the machines
  directly, as when Prometheus is down. A real answer is about 1 KB per
  machine. Own builds can change the limits (`PROM_MAX_RESPONSE_BYTES`,
  `PROM_RESPONSE_MS`).
- The clock is only taken from Prometheus if the time it sends is plausible.
  Values that aren't numbers (`+Inf`, `NaN`) show as `--`.
- New console command `factory-reset`: erases all settings and the saved
  Wi-Fi, then restarts. `reset` keeps the Wi-Fi as before. Use it before
  giving a display away.
- The settings page shows how long the display has been running, its free
  memory and the largest answer from Prometheus so far; the serial log
  prints the same every hour.

## 1.10.0 - 2026-12-16

- **Security:** the display no longer accepts firmware over the network
  without a password. The official firmware has no network upload at all
  (ArduinoOTA): updates come only from the settings page, from the project's
  own releases. Your own builds can turn it back on with
  `ENABLE_ARDUINO_OTA 1` and a password of at least 16 characters, see
  [docs/BUILDING.md](docs/BUILDING.md). The boot screen shows the display's
  network name instead of `<name>.local`.
- The settings page no longer shows or accepts the OTA password (`ota_pass`).
  It is set over the USB cable only (serial console).
- **Security:** the setup hotspot no longer accepts a firmware upload. Only
  the Wi-Fi setup itself answers there; the setup library's other pages
  (firmware upload, erase, restart, info) are switched off.
- **Security:** the setup hotspot has a password now, new each time it
  opens. The QR code includes it, so scanning works as before; to join by
  hand, type the password shown on the display. Before, the hotspot was an
  open network: someone nearby could read the Wi-Fi password you typed in.
- The hotspot from the menu closes after 30 minutes even while a phone is
  connected, and its countdown keeps moving instead of stopping at 9:59.
- The settings page closes after 20 requests with a wrong key; open it again
  from the menu. It only answers to the address shown on the display, and
  links on it (release notes) no longer carry the page's key along.
- The installer page brings its own copy of the flashing tool (ESP Web
  Tools) instead of loading it from a CDN, and releases are built with
  pinned build tools.
- Server examples: the Docker Compose setup no longer turns on Prometheus'
  lifecycle API (anyone on the LAN could stop Prometheus with it). New and
  optional: a read-only proxy for Docker Compose and a NetworkPolicy for
  Kubernetes, see
  [Keeping Prometheus private](deploy/README.md#keeping-prometheus-private).
  If you use the Compose example, pull the change and run
  `docker compose up -d`.
- A display on 1.9.0 or older does not find this update by itself: install
  it once from the
  [installer page](https://pymick.github.io/lilygo-tdisplay-s3-prometheus-monitor/)
  (it offers **Update**, which keeps the settings). From 1.9.1 on, use
  **Check for updates** on the settings page as usual.

## 1.9.1 - 2026-12-14

- The project is now called **lilygo-tdisplay-s3-prometheus-monitor**. The
  installer page and updates come from the new address. A display on 1.9.0
  or older cannot find updates any more: install 1.9.1 once from the
  [installer page](https://pymick.github.io/lilygo-tdisplay-s3-prometheus-monitor/),
  without Erase, and the settings are kept.

## 1.9.0 - 2026-12-14

- The runner night animation is gone. The night screen now picks from cube
  grid, square tunnel and infinite zoom. A display set to the runner shows a
  different one each night instead.
- Tidier repository: the firmware lives in `firmware/`, build scripts in
  `scripts/`. The README is for using the display;
  [docs/BUILDING.md](docs/BUILDING.md) is for building it.
- Builds use PlatformIO only. The Arduino IDE instructions are gone.
- **Pick your own accent colour** on the settings page (*Colours*): the
  green of prompts, healthy bars and machines that are up. *Default* brings
  back the standard green. When building yourself, `COLOR_OK` in
  `user_config.h` is now `ACCENT_COLOR 0xRRGGBB`.

## 1.8.1 - 2026-12-13

- After an update the settings page waits until the new version counts as
  good (about 30 seconds on Wi-Fi) before it says *Updated*.
- If a new version crashes and the display goes back to the old one, the
  settings page stays open and says so, instead of showing "closed".

## 1.8.0 - 2026-12-13

- **Updates from the settings page.** *Check for updates* asks GitHub for the
  latest release; *Install* downloads it over Wi-Fi and restarts, with the
  progress on the display. Settings are kept, no cable needed.
- Only official releases, only over HTTPS from the project's own release
  page, checked against its size and MD5 before it is used.
- A new version has to prove itself: if it crashes, or is not back on Wi-Fi
  within 5 minutes, the display goes back to the version it had before, and
  the settings page says so.
- New default colours: lime, amber and red on plain black, without the
  coloured glow behind the panels. (Set `GLOW_COLOR_1` / `GLOW_COLOR_2` in
  `user_config.h` to bring the glow back.)

## 1.7.0 - 2026-12-13

- **Wi-Fi setup on the installer page.** Right after installing, the
  installer asks for your Wi-Fi and sends it to the display over the USB
  cable (Improv Serial). *Visit device* then opens the settings page for
  Prometheus and the time zone. A first setup at a computer needs no phone.
- Connecting with the installer page later offers *Visit device* (opens the
  settings page for 15 minutes, like the menu) and *Change Wi-Fi*.
- The setup hotspot and the QR code stay for setups without a computer and
  for moving to a new network.

## 1.6.0 - 2026-12-13

- **Settings page for your phone.** Hold the upper button for 5 seconds: a
  menu offers *Settings* and *Hotspot*. *Settings* shows a QR code for a
  page in your normal network with nearly every setting: machines (pin,
  name, reorder, add by address), Prometheus, brightness, orientation,
  night screen, colours, time zone. *Save and restart* applies them.
- The settings page only exists while it is open: 15 minutes after picking
  *Settings* on the display, and nothing listens otherwise. Its address
  carries a key that is new each time, so a change needs someone who has
  seen the display. No password to remember.
- Holding the upper button opens the menu instead of the hotspot right away.
  Without Wi-Fi the menu selects *Hotspot* by itself.

## 1.5.0 - 2026-12-13

First public release.

- **Install from the browser**: the
  [installer page](https://pymick.github.io/lilygo-tdisplay-s3-prometheus-monitor/)
  flashes the firmware over USB from Chrome or Edge, no build tools needed.
  An update keeps the settings.
- Machines are named after their hostname (`node_uname_info` from
  node_exporter, cut at the first dot) instead of their IP. Names in the
  `nodes` setting still win. Machines that share a hostname keep their IP.
- Hostnames are remembered across reboots, so they show even before
  Prometheus answers.
- Each release has `factory.bin` (fresh install with any ESP32 flashing tool;
  blanks the settings) and `firmware.bin` (updates over Wi-Fi, OTA).

## 1.4.1 - 2026-12-12

- Setup page: a spinner while the Wi-Fi list loads and after *Save*. The
  Wi-Fi list is scanned in the background, so it is usually ready at once.
- Once a phone is on the setup hotspot, the display shows a second QR code
  that opens the setup page, for phones that don't open it by themselves.
- The display shows when it is joining the chosen Wi-Fi, and when that fails
  (wrong password), with what to do next.

## 1.4.0 - 2026-12-12

- Setup from the phone: without Wi-Fi settings, or after holding the upper
  button for 5 s, the display opens its own Wi-Fi hotspot and shows a QR code.
  The setup page (WiFiManager) saves Wi-Fi, Prometheus and the time zone.

## 1.3.0 - 2026-12-12

- Settings are stored on the device (NVS) and changed over the serial console
  (`help`, `get`, `set`, `unset`, `reset`, `reboot`), so one firmware fits
  everyone. Build-time defaults moved from `config.h` to the optional
  `user_config.h`.
- PlatformIO build with pinned versions, and a GitHub Actions build on every
  push.
- `deploy/` examples for Prometheus with Docker Compose and Kubernetes
  (kube-prometheus-stack).

## Before 1.3.0

Personal prototype: settings compiled in, built with the Arduino IDE only.
