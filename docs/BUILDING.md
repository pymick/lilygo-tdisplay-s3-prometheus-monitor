# Building and changing the firmware

For using the display, the [README](../README.md) is all you need. This page
is for changing the code, building it yourself and making releases.

## Repository layout

```
firmware/                 the firmware (PlatformIO src_dir)
  main.cpp                setup() / loop()
  settings.h              defaults for everything, board pins, FW_VERSION
  user_config.example.h   optional build-time defaults: copy to user_config.h (gitignored)
  cfg.cpp/.h              settings in use: saved on the device (NVS), else the defaults
  console.cpp/.h          serial console to change settings (type "help")
  portal.cpp/.h           setup hotspot with QR code (WiFiManager)
  webcfg.cpp/.h           settings page in your network, opened from the menu
  webcfg_page.h           the settings page itself (HTML, CSS, JS)
  improv.cpp/.h           Wi-Fi setup over USB from the installer page (Improv Serial)
  fwupdate.cpp/.h         firmware updates from GitHub, started from the settings page
  update_roots.h          certificates the update download trusts (scripts/make_roots.py)
  qr.cpp/.h               QR codes for the screens
  tz_list.h               time zones offered on the setup and settings pages
  net.cpp/.h              Wi-Fi, reconnect watchdog, NTP, OTA
  prometheus.cpp/.h       PromQL queries, node discovery, TCP fallback (background task)
  model.cpp/.h            per-node data shared by network task and UI
  ui.cpp/.h               screens (sprite in PSRAM, pushed in one go)
  night_savers.h          the night animations
  buttons.cpp/.h          debounced short / long press
  logic/                  pure code without Arduino (versions, names, node map,
                          colours, Improv packets, update signatures, the
                          new firmware's trial): also builds on a computer
test/                     unit tests for firmware/logic/ (pio test -e native)
scripts/
  merge_bin.py            build step: factory.bin, installer files, update.json
  make_roots.py           writes firmware/update_roots.h
deploy/                   server side: Docker Compose, Kubernetes (Helm / Flux)
web/index.html            browser installer page (GitHub Pages, ESP Web Tools)
imgs/                     pictures for the README
platformio.ini            board settings, pinned core and libraries, OTA and test envs
```

## Building with PlatformIO

[`platformio.ini`](../platformio.ini) pins the esp32 core (2.0.14, LilyGO's
tested version; TFT_eSPI does not work on 3.x), TFT_eSPI, ArduinoJson and
WiFiManager, and holds all board settings. Nothing to set up by hand. It
works on Windows, macOS and Linux.

1. Install [PlatformIO](https://platformio.org/install): either the VS Code
   extension, or the command line tool (`pip install platformio`).
2. Optional: copy `firmware/user_config.example.h` to `firmware/user_config.h`
   and enter your settings, so they are built in (see below). Without it you
   set up the display from the phone after flashing, like a release.
3. Connect the board by USB-C and run:

```
pio run -t upload        # build and flash; the first build downloads the toolchain
pio device monitor       # serial log and settings console
```

If the upload does not start: hold **BOOT**, press and release **RST**,
release **BOOT**, then upload again. Press **RST** when it has finished.

Each build also writes, in `.pio/build/t-display-s3/`:

- `factory.bin`: bootloader, partition table and app in one image, to flash
  at offset `0x0` with any ESP32 tool (it blanks the settings).
- `flasher/`: the browser installer's files (`manifest.json`, the parts,
  `update.json`).

With the VS Code extension, `pio` only works in terminals opened after the
extension has finished starting (when its icons appear in the status bar).
If PowerShell says *"pio is not recognized"*, close the terminal and open a
new one, or use the status bar buttons (→ upload, plug = serial monitor).
Wait for the first project setup to finish before the first build: two
builds at once in the same project fail with odd errors.

On Windows, keep the project in a short path (for example `C:\src\...`). The
compiler fails with `CreateProcess: No such file or directory` when paths get
longer than 260 characters.

## Tests and checks

CI ([`build.yml`](../.github/workflows/build.yml)) runs these on every push
and pull request, and the release workflow runs the first two before it
builds. They also work locally:

```
pio test -e native                          # unit tests, on this computer
pio check --fail-on-defect=high             # static analysis (cppcheck), firmware/ only
pio test -e device-test                     # signature tests on the display (USB), not in CI
```

- **Unit tests** cover `firmware/logic/`: version comparison, node map and
  colour parsing, machine names, the Improv packet reader (with a
  random-input run), the update signature check and the trial of a new
  firmware (when it is kept, when it gives up). Code there must not
  include Arduino or ESP-IDF headers (mbedtls is fine); keep the Arduino side
  (`String`, `Serial`, Wi-Fi) in the module that calls it. `pio test` needs a
  C++ compiler on the PATH: gcc or clang (Linux, macOS with the Xcode command
  line tools, Windows with [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw)
  or MinGW-w64). CI adds AddressSanitizer and UndefinedBehaviorSanitizer.
- **mbedtls:** the first `pio test -e native` downloads mbedtls 2.28.4, the
  version in the display's Arduino core, from GitHub into `.pio/native-libs/`
  and checks its SHA-256 ([`scripts/native_mbedtls.py`](../scripts/native_mbedtls.py)).
- **Signature vectors:** `test/test_sig/vectors.h` holds public keys and
  signatures made with openssl by `test/test_sig/make_vectors.sh` (throwaway
  keys, never the release keys). `pio test -e device-test` runs the same
  tests on the display, where mbedtls uses the chip's SHA and bignum
  hardware. It replaces the firmware: flash it again afterwards (settings
  are kept).
- **Warnings:** `firmware/` builds with `-Wall -Wextra`. CI adds `-Werror`,
  so a new warning fails the build there, not on your machine.
- **Static analysis:** fails on defects of severity *high*. The *low*
  findings (mostly "function is never used", because cppcheck looks at one
  file at a time) don't fail it.

## Build-time defaults (`user_config.h`)

`firmware/user_config.h` sets the defaults the firmware starts from: Wi-Fi,
Prometheus, node names, and things that are build-time only (the other
colours, timings, the glass effects). `firmware/user_config.example.h` lists them all
with comments; anything you leave out falls back to `firmware/settings.h`.
The file is gitignored, so your Wi-Fi password never ends up in git.

A value saved on the device (settings page, setup hotspot, serial console)
wins over the build default; `unset <key>` in the serial console goes back
to it. Updating from the settings page replaces your build with the
official release: saved settings stay, your build defaults don't.

## Updates over Wi-Fi from your own build (OTA)

The official release has no network upload: nothing listens on the network
unless you open the settings page or the setup hotspot. For your own builds,
turn ArduinoOTA on in `user_config.h`:

```c
#define ENABLE_ARDUINO_OTA 1
#define OTA_PASSWORD       "at-least-16-random-characters"
```

The password needs at least 16 characters (the build stops otherwise). You
can also leave `OTA_PASSWORD` empty and set `ota_pass` over the serial
console. Without a password, ArduinoOTA stays off. Flash this build once over
USB. From then on the boot screen shows `ota  <hostname>.local`, and with the
display on the same network:

```
# PowerShell
$env:OTA_PASSWORD = "your-ota-password"; pio run -e ota -t upload
# macOS / Linux
OTA_PASSWORD=your-ota-password pio run -e ota -t upload
```

This uses `homelab-display.local`. If mDNS doesn't work on your network, add
`--upload-port 192.168.x.y`. The display shows a progress bar and restarts.
A new build is on trial like an update from GitHub: it is kept after 30 s on
Wi-Fi and, if Prometheus answered before the upload, an answer from
Prometheus. If it hasn't managed that within 5 minutes, crashes, restarts, or
its `loop()` stands still for 60 s, the display goes back to the previous
one. ArduinoOTA only listens again once the new build is kept.

Installing the official release from the settings page turns ArduinoOTA off
again (the release doesn't contain it). To get back, flash your build over
USB.

Why so strict: ArduinoOTA's password check is weak (an MD5 challenge that
can be cracked offline from one recorded upload), and the firmware itself
travels unauthenticated. Treat it as a tool for your desk, not for a display
other people's devices can reach.

## Hardware notes

Pins, checked against LilyGO's `pin_config.h` and the pin map in their repo:

| Function             | GPIO |
|----------------------|------|
| LCD power enable     | 15 (must be HIGH, the firmware does this) |
| Backlight            | 38 (PWM, setting `backlight`) |
| BOOT button          | 0  |
| User button          | 14 |
| LCD 8-bit bus        | D0-D7 = 39, 40, 41, 42, 45, 46, 47, 48; WR 8, RD 9, DC 7, CS 6, RST 5 |

Mounted landscape with USB-C on the right is `setRotation(1)` in TFT_eSPI,
180° from LilyGO's factory orientation (`setRotation(3)`, USB-C on the
left). Seen this way, GPIO14 is the upper button and GPIO0 (BOOT) the lower
one. The partition table (`app3M_fat9M_16MB.csv`) has two 3 MB app slots,
which updates over Wi-Fi need.

USB CDC is on at boot (`Serial` is the native USB port). Serial output never
blocks, even when no computer reads it, so the display also runs from a
server's USB port.

## Making a release

Releases are signed: from 1.11.0 on, displays only install an update whose
`update.json` carries a signature from one of the public keys in
[`firmware/update_keys.h`](../firmware/update_keys.h), and only if the
download hashes to the signed SHA-256. The private keys stay offline with
the maintainer, never on GitHub, so a release takes one step on your own
computer between building and publishing.

1. Set `FW_VERSION` in `firmware/settings.h`, and add a section
   `## <version> - <date>` to [`CHANGELOG.md`](../CHANGELOG.md). Commit and push.
2. Tag the commit and push the tag:
   ```
   git tag v1.11.0
   git push origin v1.11.0
   ```
   The [Release workflow](../.github/workflows/release.yml) runs the tests,
   checks that the tag matches `FW_VERSION` and is newer than the latest
   release, builds the firmware and the installer page, and keeps them as
   the run's artifact `release-<version>`. It publishes nothing. Its summary
   shows the SHA-256 of `firmware.bin`.
3. Download that artifact from the run's page, unzip it, and sign (Git Bash
   on Windows):
   ```
   bash scripts/sign_update.sh sign release/homelab-display-1.11.0-firmware.bin <path to update-current.key>
   ```
   It shows the size and SHA-256 (compare them with the run's summary), asks
   for the key's passphrase, checks the result against `update_keys.h` and
   prints the signature.
4. Actions → **Publish release** → *Run workflow*. Under *Use workflow from*
   pick the tag (Tags tab), paste the signature, run. The
   [Publish workflow](../.github/workflows/publish.yml) takes the files of
   step 2's run, checks the signature again, creates the GitHub Release with
   the notes from the changelog, and puts the firmware and the signed
   `update.json` on the installer page.

A tag with a dash (`v1.12.0-beta.1`) becomes a pre-release and leaves the
installer page alone.

Once the Pages deploy is through, displays offer the new release under
*Check for updates*. Release builds look for `update.json` on their own
repository's page, so a fork's releases update the fork's displays; a fork
that publishes releases puts its own public keys in `update_keys.h`.

**Keys.** There are two key pairs: *current* signs every release, *next*
is a spare that displays already trust. If *current* is lost or leaks, sign
with *next*, and ship a release whose `update_keys.h` has a new spare. If
both are lost, displays can only be updated over USB. To make a key pair
(asks for a passphrase):

```
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -aes-256-cbc -out update-current.key
openssl pkey -in update-current.key -pubout -out update-current.pub
```

Only the `.pub` file goes into `update_keys.h` (the unit tests check that
both keys there are valid P-256 keys). Keep each `.key` file and its
passphrase in two offline places.

Every release has these files for other tools:

| File | Use |
|---|---|
| `homelab-display-<version>-factory.bin` | Fresh install with any ESP32 flashing tool, at offset `0x0`, e.g. `esptool.py --chip esp32s3 write_flash 0x0 homelab-display-1.9.0-factory.bin`. Blanks the settings. |
| `homelab-display-<version>-firmware.bin` | The app alone, for updates over Wi-Fi. Keeps the settings. |
| `SHA256SUMS` | Checksums of both. `gh attestation verify <file> -R <owner>/<repo>` shows which workflow run built a file. |

**Trying the installer page before a release:** build, copy
`web/index.html` into `.pio/build/t-display-s3/flasher/`, and serve that
folder: `python -m http.server 8000 -d .pio/build/t-display-s3/flasher`,
then open `http://localhost:8000` in Chrome or Edge.

## Update certificates

The update download only trusts the root certificates in
`firmware/update_roots.h` (Let's Encrypt, DigiCert, Sectigo: what GitHub
Pages has used). If GitHub Pages moves to another certificate authority,
*Check for updates* fails with a connection error. Add its root to the list
in [`scripts/make_roots.py`](../scripts/make_roots.py) and run it (needs
Python's `certifi`):

```
python scripts/make_roots.py
```
