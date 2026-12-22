# Homelab status display

![The display on a desk, showing three machines: one down, two with their CPU, RAM, disk and temperature](imgs/hero.jpg)

Firmware for a LilyGO **T-Display-S3** (non-touch) that shows the health and
load of every homelab machine on the 1.9" LCD. It reads node_exporter metrics
from Prometheus over Wi-Fi. If Prometheus is down, it checks each machine
directly with a TCP connect to port 9100.

You install it from your browser, set it up from your phone, and update it
from your phone. No build tools needed.

**You need:**

- A LilyGO T-Display-S3, the non-touch version (ESP32-S3, 16 MB flash, 8 MB PSRAM).
- A computer with Chrome or Edge and a USB-C cable, for the first install.
- Prometheus with node_exporter on your machines. Ready-made setups are in
  [`deploy/`](deploy/README.md), see [Server side](#server-side).

Want to change the code? See [docs/BUILDING.md](docs/BUILDING.md).

## Install from your browser

![Three steps: connect and install on the installer page, enter your Wi-Fi, and the display shows your machines](imgs/install.jpg)

1. Set up Prometheus and node_exporter first (see [Server side](#server-side)).
2. Open the **[installer page](https://pymick.github.io/lilygo-tdisplay-s3-prometheus-monitor/)**
   in Chrome or Edge on a computer (Firefox, Safari and phones can't flash over USB).
3. Connect the display by USB-C, click **Connect and install** and pick its port.
   - First install: tick **Erase device** when asked.
   - Update: leave it unticked, and your settings are kept. (Once the
     display is mounted, [updating from the settings page](#updating-the-firmware)
     is easier.)
4. After a fresh install, the page offers to **connect the display to
   Wi-Fi**: pick your network and enter its password. The display joins
   over the USB cable, with no phone needed.
5. Click **Visit device**. The display's settings page opens: enter your
   Prometheus address and time zone and tap **Save and restart**. Done.

Skipped the Wi-Fi step, or it didn't show up? The display shows a QR code
for setting it up from your phone instead: see
[First setup from your phone](#first-setup-from-your-phone). Connecting with
the installer page later works too: it offers *Visit device* (which opens the
settings page for 15 minutes, as the menu does) and *Change Wi-Fi*.

If connecting fails, hold **BOOT**, press and release **RST** (the small
button on the side), release **BOOT**, and try again.

Give the display a fixed IP with a DHCP reservation on your router, so its
address stays the same.

## First setup from your phone

When no Wi-Fi is set up, the display opens its own Wi-Fi network
(`HomelabDisplay-XXXX`) and shows a QR code. The network has a password,
new each time it opens, shown on the display and included in the QR code.

1. Scan the QR code with your phone's camera and join the network it offers.
   If nothing happens, join `HomelabDisplay-XXXX` in your phone's Wi-Fi
   settings instead, with the password shown on the display.
2. The setup page opens by itself. Once your phone is connected, the display
   shows a second QR code: if the page didn't open, scan that one, or open
   `http://192.168.4.1` in the browser.
3. Pick your Wi-Fi and enter its password. Below that, enter the Prometheus
   IP, port and job (see [`deploy/README.md`](deploy/README.md)) and choose
   your time zone. Tap **Save**.
4. The display joins your Wi-Fi (this takes up to 20 seconds, and your phone
   may drop off the setup network meanwhile), restarts and shows your
   machines. Only Wi-Fi details that worked are saved: with a wrong password
   the display says so and the setup network stays open for another try.

**New Wi-Fi, or moved house?** Hold the upper button for 5 seconds and pick
**Hotspot** in the menu (see below). The setup hotspot opens again with your
current values filled in and a new password; it closes by itself after 10
minutes if you don't use it, and after 30 minutes in any case.

Only Wi-Fi, Prometheus and the time zone are on the setup page. Everything
else is on the settings page.

## Buttons and screens

The display is meant to be mounted landscape with USB-C on the right. Then
the button above the port is the **upper button**, the one below it (BOOT)
the **lower button**.

- Upper button: previous machine.
- Lower button: next machine, so you step down the rack.
- Long press on either: back to the overview.
- Hold the upper button for 5 seconds: the [menu](#changing-settings-from-your-phone).

For a few seconds after power-on, the boot screen shows arrows that should
point at the two buttons and the USB-C port. If the screen is upside down,
change *Orientation* on the settings page. The buttons follow, so the upper
button is always "previous".

![The four screens: overview, detail with the CPU history, alert with two machines down, and the night animation](imgs/screens.jpg)

| Screen | Content |
|---|---|
| Overview (default) | Made to be read from about 1 m away. Header: "x/y up", clock. One machine: large name and state, then CPU / RAM / disk / temperature as big numbers with thick bars. Two or three machines: one card each, with the name and the four values in a row. More than three: pages flip every 5 s. The bottom line only appears for Wi-Fi or Prometheus trouble, or when there are pages. |
| Detail | Large CPU %, 30 min CPU history, RAM / disk / temperature bars, load 1/5/15, uptime, network rx/tx. Returns to the overview after 30 s without a press. |
| Alert | Takes over when a machine goes down. Shows each down machine and since when. Any button dismisses it. It comes back if another machine goes down, or if one that recovered goes down again. |
| Menu | Hold the upper button 5 s: Settings or Hotspot, see below. |
| Night | From 23:00 to 06:00: a calm [animation](#night-animations) with the clock and an up/down dot in the corner. Any button shows the stats; after 15 minutes without a press the animation returns. Alerts still take over. Needs a valid clock. |

### Night animations

Pick one under *Night → Animation* on the settings page, or *a different
one each night* (the default).

<table>
  <tr>
    <td align="center"><img src="imgs/night-cube.gif" alt="Cube grid: flying through a grid of wireframe cubes"><br><b>cube grid</b></td>
    <td align="center"><img src="imgs/night-tunnel.gif" alt="Tunnel: a twisting tunnel of squares"><br><b>tunnel</b></td>
    <td align="center"><img src="imgs/night-zoom.gif" alt="Zoom: an endless zoom into a spiral of dots"><br><b>zoom</b></td>
  </tr>
</table>

Colour means status only:

- Green: below 70 %. The green is the accent colour, which you can change on
  the settings page.
- Amber: 70-90 %.
- Red: above 90 %, or the machine is down.
- Grey: unknown or stale.

Temperature uses 70 / 85 °C instead. All thresholds are on the settings
page. Values refresh every 10 s, the CPU history every 60 s.

## Changing settings from your phone

![The display shows a QR code; scanned with a phone, it opens the settings page](imgs/settings.jpg)

Hold the **upper button** for 5 seconds (the display counts down). A menu
opens with two items:

| Item | What it does |
|---|---|
| **Settings** | Shows a QR code for the settings page. Scan it with a phone on the same Wi-Fi as the display: machines (names, order), Prometheus, brightness, orientation, night screen, accent colour and thresholds, time zone, firmware updates. |
| **Hotspot** | Opens the setup hotspot, for a new Wi-Fi network or password. |

The buttons move up and down; the selected item opens after 6 seconds
without a press. Without Wi-Fi, Hotspot is selected.

On the settings page, change what you like and tap **Save and restart**. The
display restarts to use the new values (about 20 seconds) and the page
reloads by itself.

**Why the walk to the display?** The settings page has no password. Instead
it only exists while it is open: picking Settings opens it for 15 minutes,
and nothing listens on the network otherwise. The address in the QR code
carries a key that is new each time (`?k=K7PX2M`); requests without it are
refused, so someone has to have seen the display to change anything. On a
computer, type the address shown under the QR code. Saving keeps the page
open across the restart; after 15 minutes it closes and the next change
needs a new code. A USB cable counts as being at the display too: *Visit
device* on the installer page opens the page the same way.

After 20 requests with a wrong key the page closes; open it again from the
menu. It only answers to the address shown on the display, not to a name
your router gives it. The page uses plain HTTP inside your network: while
it is open, someone who can read your Wi-Fi traffic could see the key.

Machines appear on the page by themselves once Prometheus scrapes them. Give
one a name to pin it: named machines come first, in the order you set with
the arrows; the rest follow, named after their hostname. **+ add a machine by
address** is for a machine Prometheus does not scrape: the display then
checks it directly (up or down, no stats).

Wi-Fi and the static IP are not on the settings page: a wrong value there
would cut the page off. Use the hotspot (or the [serial console](#serial-console)) for those.

## Updating the firmware

Open the settings page (hold the upper button 5 s, pick Settings, scan the
code) and tap **Check for updates** at the bottom. If there is a newer
release, tap **Install**. The display downloads it from GitHub, shows the
progress and restarts, in about a minute. Your settings are kept, and the
page reloads with the new version.

- Only official releases are offered (no pre-releases), and only from this
  project's release page on GitHub Pages, over HTTPS. From 1.11.0 on, the
  display only installs a release signed with the project's key, which is
  kept offline, never on GitHub. It checks the download against the signed
  SHA-256 before it switches to it.
- A new version has to show it works: back on Wi-Fi, an answer from
  Prometheus and a working check for updates, usually within a minute. If it
  crashes, hangs or doesn't manage that within 5 minutes, the display goes
  back to the version it had before, and the settings page says so. Don't
  save settings during that minute: the restart would go back too.
- The display needs internet access for this (only the check and the
  download). Without it, update from a computer with the
  [installer page](#install-from-your-browser): it offers **Update**, which
  keeps the settings.

What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## Server side

The display reads node_exporter metrics from Prometheus.
[`deploy/README.md`](deploy/README.md) explains what it needs and has
ready-made setups for:

- **Docker Compose** on one machine (`deploy/docker-compose/`)
- **Kubernetes** with kube-prometheus-stack, via Helm or Flux
  (`deploy/kubernetes/`)
- **A Prometheus you already run**: only the Prometheus address, port and
  job on the settings page need to match

**Adding a machine.** Install node_exporter on it and add it to Prometheus
(the steps for each setup are in `deploy/README.md`). Within one refresh it
shows up on the display, named after its hostname. For another name or a
fixed position, pin it on the settings page.

**Moving Prometheus.** Change its address on the settings page and save.
Nothing else depends on where Prometheus runs.

The display reads Prometheus without a login, so Prometheus has to answer
anyone on your LAN. [Keeping Prometheus private](deploy/README.md#keeping-prometheus-private)
shows how to narrow that down.

## When something fails

| Situation | Display |
|---|---|
| Wi-Fi drops | Amber "WI-FI LOST - RECONNECTING m:ss" banner. Last values stay visible, greyed out. Retries every 15 s and restarts after 30 min without Wi-Fi. |
| Prometheus unreachable (2 failed polls) | Red "MONITORING OFFLINE - last update hh:mm" banner. Values are greyed out. Every 15 s each known machine gets a TCP check on port 9100, so up/down and alerts keep working. |
| A machine goes down | `up == 0` from Prometheus, or a failed TCP check, twice in a row: red dot, row shows "down since hh:mm", alert screen. |
| Display restarts while Prometheus is down | Pinned machines, and machines seen earlier (saved on the device), are still known and get TCP checks. |
| No internet (NTP) | The clock is taken from Prometheus' timestamps. |

## Troubleshooting

| Symptom | Fix |
|---|---|
| Screen stays dark after installing | Press the small **RST** button on the side. |
| "prometheus not set up yet" | Prometheus wasn't entered during setup: hold the upper button 5 s, pick Settings and enter it there. |
| The setup page doesn't open after scanning | Open `http://192.168.4.1` in the phone's browser while connected to `HomelabDisplay-XXXX`. Some phones show a "no internet" notice first: tap it, or choose to stay connected. |
| Display can't join Wi-Fi after a move | Hold the upper button 5 s, pick Hotspot (it is selected already when there is no Wi-Fi) and pick the new network. |
| Wi-Fi never connects | The ESP32-S3 has 2.4 GHz only, so make sure the 2.4 GHz band is on. WPA3-only does not work, mixed WPA2/WPA3 does. |
| The settings page says "closed" | It only opens from the display, for 15 minutes: hold the upper button 5 s, pick Settings and scan the new code. An old bookmark or code doesn't work any more. |
| The settings page doesn't load | Phone and display must be on the same network (not a guest Wi-Fi, not mobile data). Some routers keep Wi-Fi devices apart ("client isolation" / "AP isolation"): turn it off for this network. |
| *Check for updates*: "Could not reach GitHub" | The display needs internet access for updates. A firewall or VLAN that keeps it local blocks this: update from a computer with the installer page instead. |
| *Check for updates*: "not signed" or "wrong signature" | The update information on GitHub doesn't carry a valid signature from the project's key, so the display installs nothing. Try again later; if it stays, please open an issue. |
| After an update the settings page says the new version "did not show it works" | It crashed, hung, or didn't manage Wi-Fi, an answer from Prometheus and a check for updates within 5 minutes, so the display went back. Check that Prometheus answers and the display can reach GitHub, then install again. The serial log names what was missing. |
| "MONITORING OFFLINE" but Prometheus runs | Open `http://<prometheus-ip>:9090/api/v1/query?query=up` in a browser. Check the firewall on the Prometheus host. Check that the job on the settings page matches `job_name` in Prometheus. |
| "No nodes found - check prom_job" | The job on the settings page differs from the job label in Prometheus: `node` for the Docker Compose setup, `node-exporter` for kube-prometheus-stack. See [`deploy/README.md`](deploy/README.md#checking-the-result). |
| A machine shows twice | A pinned address differs from the `instance` label: compare with the Targets page in Prometheus. |
| A machine shows its IP, not its hostname | Two machines report the same hostname (e.g. several `raspberrypi`), so both keep their IP: rename one, or give them names on the settings page. Or node_exporter has no `node_uname_info` (uname collector off). |
| A machine shows a random name like `3f2a9c1b7d4e` | node_exporter runs in a container and reports the container's hostname. Run it with the host network (as the compose file does), or name it on the settings page. |
| TEMP shows "--" | The machine exposes no sensor. This is normal for VMs and containers. Adjust `temp_chips` (Advanced settings) if a sensor exists under another chip name. |
| Network rates too low or 0 | The interface name doesn't match `net_regex` (Advanced settings, default `en.*\|eth.*\|wl.*`). Find the name with `node_network_receive_bytes_total` in Prometheus. |
| Disk "--" | Root is not reported as `/`. In Docker, run node_exporter with `--path.rootfs=/host`, as the compose file does (kube-prometheus-stack already does this). Or change `root_mount` (Advanced settings). |

## Serial console

Everything on the settings page, plus Wi-Fi and the static IP, can also be
changed over USB. Connect the display, open any serial monitor at 115200
baud (line ending "New Line") and type commands. Changes are saved at once
and applied after `reboot`.

```
help                                   list the commands
get                                    show all settings and where they come from
set wifi_ssid My Network
set wifi_pass my wifi password
set prom_host 192.168.1.20
set static_ip 192.168.1.50             with gateway and subnet
set tz CET-1CEST,M3.5.0,M10.5.0/3
unset prom_job                         back to the default
reset                                  remove the saved settings (Wi-Fi stays)
factory-reset                          erase the settings and the saved Wi-Fi, then restart
reboot                                 apply
wifi-setup                             open the setup hotspot (QR code)
```

Settings are stored on the device and survive restarts and firmware updates.

**Whatever the USB cable plugs into is an admin of the display.** It can
change every setting, open the settings page (*Visit device*) and flash any
firmware. That is the point when it is your laptop. If the display takes
its power from a server's USB port, every program on that server that can
open the serial port (`/dev/ttyACM0`) can do the same. If you don't want
that, power it from a USB charger or through a charge-only cable.

**Giving the display away.** Type `factory-reset` in the console: it
erases everything the display has saved, the Wi-Fi password included, and
restarts it as new (on 1.10.1 and later). `reset` alone keeps the Wi-Fi.
The installer page can do the same: connect the display there and pick
**Erase User Data**. That option shows up once the display runs the latest
version; if the page offers **Update** instead, update first, then connect
again.

## License

See [LICENSE](LICENSE).
