# Cellarion lights

Firmware for an ESP32 that lights the bottles in a wine rack. LED strips run behind the bottles; when you look for a
bottle in [Cellarion](https://github.com/jagduvi1/Cellarion), its place lights up, and a rack can show its drink
windows in colour.

Cellarion is the brain. It sends the device a **frame**: ranges of LEDs, each with a colour, an effect (steady,
pulse, blink), a brightness and a time to live. The device shows frames and knows nothing about racks, bottles or
wines; the mapping from a bottle's place to its LEDs lives in Cellarion. The protocol is
[docs/cellar-lights.md](https://github.com/jagduvi1/Cellarion/blob/main/docs/cellar-lights.md) in the Cellarion
repository. Cellar lights is in early access in Cellarion: the *Light controllers* settings show for members who
turned on *Try new features early*.

- **Code:** GNU AGPL 3.0 or later ([LICENSE](LICENSE)).
- **Build guide** (parts, power, wiring, set-up): in [`guide/`](guide/), under CC BY-SA 4.0.

## What you need

- **A classic ESP32 board** (ESP32-WROOM-32 or -WROVER): an ESP32 DevKit, a "D1 Mini ESP32" and the like. This is
  the board the firmware is built and tested for (PlatformIO env `esp32dev`).
  The firmware also compiles for the ESP32-C3 and ESP32-S3 (envs `esp32c3`, `esp32s3`), but it has not run on
  either, and the browser installer does not offer them.
- **LED strips with one data wire** at 800 kHz: WS2812B, WS2813, WS2815, SK6812, with three colours or with a white
  LED (RGBW). Up to 8 strips on their own pins, 2,048 LEDs on all of them together.
- A computer with Chrome or Edge for the first install, and your Wi-Fi.

## Install

### From the browser

Open the installer page, **https://jagduvi1.github.io/cellarion-lights/**, connect the board with a USB data cable
and press the button. Right after installing, the page offers **Connect to Wi-Fi** (it talks to the device over
the cable, using [Improv Wi-Fi](https://www.improv-wifi.com/)) and then **Visit device**, which opens the device's
own page.

On Windows a board may need the driver of its USB chip before a port shows up (CP210x or CH340; the name is printed
on the chip next to the USB socket).

Installing again from the same page on a board that runs Cellarion lights is an **update**: Wi-Fi, the page
password, the server, the token and the strips stay. (The installer writes the four parts of the firmware at their
own addresses and leaves the settings area alone; a new install may erase the whole chip first, and asks.)

### With PlatformIO

```
cd firmware
pio run -e esp32dev -t upload
```

This also keeps the settings.

### With esptool

Each release has `cellarion-lights-<version>-esp32-full.bin`, one image from address 0:

```
esptool.py --chip esp32 write_flash 0x0 cellarion-lights-<version>-esp32-full.bin
```

A full image **erases the settings** (Wi-Fi, password, token), like a new board.

## Set it up

1. **Wi-Fi.** From the installer page (above), or: when it cannot reach a saved network the device opens a Wi-Fi
   network of its own, `cellarion-lights` (open, no password; see [below](#the-set-up-network)). Join it with a
   phone; its page opens by itself (if not, open any `http://` address in the browser, such as
   `http://cellarion.lights/`: on that network every name leads to the device). Choose your home network there.
2. **A password for the device's page.** The first visit asks you to **press the board's BOOT button once**, and
   then for a password (8 to 64 characters). The BOOT press must come within 15 minutes of the device starting;
   the form is then open for 10 minutes. Only someone with the board in hand can choose the first password, so a
   device that is not set up yet cannot be claimed by anyone else on the network. Missed the 15 minutes? Start the
   device again (unplug it, or press its EN/RST button) and press BOOT once the page asks. Every later visit asks
   for the password, on your home network and on the set-up network.
   Coming from the installer's *Visit device*, the board is still on its USB cable next to you: press BOOT (the
   small button marked BOOT or IO0 beside the USB socket) when the page asks; the page opens the form by itself.
3. **Connect it to Cellarion.** In Cellarion: *Settings → Light controllers → Add controller*. Cellarion shows the
   controller's token once; copy it. On the device's page, under *Cellarion*, enter the server address
   (`https://cellarion.app`, or your own Cellarion) and paste the token. In Cellarion the controller now shows as
   connected, and *Test lights* makes the first three LEDs of each strip pulse green.
4. **The strips.** Under *LED strips*: the GPIO of each strip's data wire, its number of LEDs and its colour order.
   You do not need to know the strip's name: the tests on the page light the first LEDs and ask what colours you
   see (that gives the colour order, and whether the strip has a white LED), and move one lit LED along the strip
   until you find the last one. GPIO 16 is the default for strip 1. Avoid GPIO 2, 12 and 15: they decide how the
   chip starts, so a strip or a level shifter on them can keep the board from starting.
5. **Power.** Under *Power*: how the strips get their power (below), and a top brightness.
6. **A power relay** (optional). If a relay on your board, or one you add, switches the strips' power, give each strip
   the GPIO of its relay under *LED strips* (None by default; strips may share one; tick *The relays close on a
   low signal* for an active-low relay). A relay closes only while its strips have something to show, and opens two
   seconds after they go dark; the device sends no data to a strip whose relay is open. The strip tests close the
   relay chosen in their row, saved or not. A relay pin cannot be a strip's data wire. GPIO 12 is a start-up pin:
   fine when the board has its relay wired there (the Domraem ESP32 USB-WLE-A does), but a separate relay module
   with a pull-up on it can keep the board from starting.

At the bottom of the page, *Device log* shows the device's recent log lines (collapsed until opened), for boards
you cannot reach over a serial cable.

Then set up a rack's lights in Cellarion: on the cellar's *Racks* page, a rack's tools (⋮) → *Set up lights*.

The device's page is at `http://<its address>/` or `http://cellarion-lights-xxxx.local/`, where `xxxx` are the last
four characters of the board's Wi-Fi MAC address (your router's list of devices and the serial log show it;
*Visit device* on the installer page opens the page by its address).

## What the first LED says during set-up

From power-up (or a change of Wi-Fi, server or token) until the device first reaches Cellarion. After that the
strips show Cellarion's frames and nothing else; a problem is told on the device's page and in Cellarion, never on
the rack.

| First LED | Means |
|---|---|
| amber, steady | joining the Wi-Fi |
| amber, slow blink | no Wi-Fi: its set-up network `cellarion-lights` is open |
| violet, steady | on the Wi-Fi, but no server or token saved yet: open the device's page |
| blue, steady | connecting to the server |
| blue, slow blink | the server was not reached (no answer, a certificate refused, plain http to an internet address); it keeps trying |
| red, fast blink | the server refused the token: add the controller again in Cellarion and paste the new token |
| off | connected |

Slow blink: one second on, one off. Fast blink: twice a second. Nothing the device shows flashes faster than
twice a second, and a pulse never dims below a fifth of its brightness, whatever a frame asks for (light that
flashes faster can bring on a seizure in people with photosensitive epilepsy).

## Power

The [build guide](guide/) shows four ways to power the strips (A to D); for the firmware they come down to two. In
way **A**, the simplest, a USB charger goes into the board and the board feeds the strip from its 5V pin. All the
current then passes through the board, so the device keeps the strips to **500 mA** in all: enough for a rack's worth
of found bottles, and a dim rack view. In ways **B, C and D** the strips' current does not pass through the board (a
split from the charger, a supply of their own, a 12 V supply); you enter the rating of that charger or supply, and the
device lets the strips use 85 % of it. Either way the device adds up what each frame would draw (every dark LED draws
about 1 mA too) and dims the frame until it fits: first the layers under the top one (a rack view under a found
bottle), down to a tenth of their brightness, so the bottle you looked for stays bright; then everything together.
It keeps a little aside for the first LED's set-up and BOOT signals, and for each lit LED's lowest step (a dimmed LED
is held at its lowest step rather than going dark), and rounds dimmed colours down, so what the strips draw never
passes the budget. The strip tests on the page stay inside it too (the other strips are dark meanwhile).

Under *Power → What one LED draws* you can change what the device takes a dark LED and one colour of an LED at full
to draw, for a strip that is not the usual kind: at least 300 µA dark and 5 mA a colour (real strips draw more;
lower figures would let the budget believe a lit strip draws almost nothing).

## The device's page and its protection

- Nothing can be changed, and no setting is shown, before signing in. A session ends after 2 hours without use.
- The first password needs a press of the BOOT button (see *Set it up*).
- The password is stored only as a salted PBKDF2 hash. The fifth wrong password in a row closes signing in for 30
  seconds, and each further one for twice as long (up to 15 minutes). Restarting the device does not reset that
  count; a press of the BOOT button does (whoever presses it has the board in hand).
- The token is never shown again once saved; leave the field empty to keep it. It is only ever sent to the server it
  was saved with: a change of the server's name, port, or http/https needs the token again.
- https servers must have a certificate that chains to the root certificates built into the firmware (Mozilla's
  list), and, once the device knows the time, that is within its dates. The time comes from `pool.ntp.org`; a network
  that blocks it only means the dates are not checked. Plain http is for a server on the home network only: the
  device refuses to send its token over plain http to an internet address.
- The page answers only to its own names: its IP address, `cellarion-lights-xxxx`, and that name under a domain that
  exists only on a home network (`.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain`). Another web
  site cannot reach it through a name of its own (DNS rebinding). A change sent from another web page (its `Origin`)
  is refused, so a page elsewhere cannot make your browser post to the device, not even wrong passwords.
- The device's web server answers one request at a time, and every request must arrive whole within a time limit
  and a size limit (a copy of the Arduino core's web server with those limits, `firmware/lib/WebServer`, see its
  `NOTICE`), so a slow or endless request cannot hold the device.
- **Forgot the password?** Hold the board's **BOOT** button while the device runs. After 5 seconds the first LED
  blinks orange: let go, and the page password and the token are cleared (Wi-Fi, server and strips stay). Keep
  holding to 15 seconds, until it blinks red, and everything is erased, Wi-Fi too. Holding BOOT *while plugging the
  board in* does nothing here: then the chip starts its USB download mode instead of the firmware.
- **Giving a board away, or lost one?** Erase it over USB first: `esptool.py --chip esp32 erase_flash` (a reset from
  the page or with BOOT clears the settings, but the flash can still hold old copies of them until they are written
  over; `erase_flash` wipes the whole chip, and the board is then installed afresh). Anyone with the board
  in hand can read its flash, the token too, so for a board that is lost or stolen, remove the controller in
  Cellarion (*Settings → Light controllers*): its token stops working at once.

### The set-up network

The set-up network `cellarion-lights` is an open Wi-Fi network (no Wi-Fi password): a password the owner has to
type would have to be printed somewhere, and the board has no screen. It is protected instead by the page behind
it: the same page password as at home, and for a new device the BOOT press. It is on the air only when needed:

- when the device cannot join its saved network within 30 seconds of starting, or a network just given on its
  page within 20 seconds;
- after it has been on its network, only when the network has been gone for **30 minutes**. A router that restarts
  or a short outage does not open it; a network whose name or password changed is what it is for, and unplugging
  the device brings it up within 30 seconds.

While it is open the device keeps trying the saved network (every 30 seconds, every 2 minutes while a phone is on
the set-up network) and closes the set-up network as soon as it is back. Its address is `192.168.N.1` (N from 4 to
35, from the board's MAC address), so two devices' set-up pages are different web sites to a phone.

## Updates

- **From the device's page:** *Firmware* → upload `cellarion-lights-<version>-esp32-app.bin` from a release. The new
  firmware is only started when it has arrived whole, is meant for this chip, passes the image check and carries the
  mark every Cellarion lights firmware carries. That mark is a check against uploading the wrong file (say, the
  firmware of another project, which would lock you out of the page), not a proof of who made the file: images are
  not signed, so upload only files from this project's releases or your own build. A broken upload restarts the
  device on the firmware it had. While a new firmware is still on trial (below) an upload is refused, so the
  firmware it would go back to is never overwritten.
- **From the installer page:** as above; the settings stay.
- **Going back by itself:** a new firmware starts on trial. It is kept once its page has been reachable for 30
  seconds (on the home network or on the set-up network). If that has not happened within 3 minutes, or it crashes
  before, the board goes back to the firmware it had. Not reaching Cellarion is no reason to go back: the server may
  just be down.

## What it sends to the server

It holds one stream open (`GET /api/lights/stream`) and reports its status (`POST /api/lights/status`): firmware
version, its strips and their LED counts, the power budget, the Wi-Fi signal, free memory, uptime and the last
connection problem. To a server on the internet it reports when the stream opens (at most once in 10 minutes), after
a change of its settings, and every 6 hours; to a server on the home network also every minute. Its address on the
home network and its pins go only to a server on the home network. Reconnecting waits 1 second, doubling up to 60,
with some randomness, and never more than 25 tries in 15 minutes, so a flaky Wi-Fi does not use up the server's
limits. A refused token (`401`, `403`, or the server's own `404`: no controller has this token) waits 30 minutes
before the next try; a `404` from a proxy in front of the server, which it answers while the server restarts, is
retried like no answer.

Apart from the server, the device asks `pool.ntp.org` for the time once it is on the Wi-Fi (and every few hours
after), to check the dates of the server's certificate. Nothing else goes out to the internet (on the home network
it answers to its name over mDNS).

## Developing

```
firmware/                 PlatformIO project
  src/                    the parts that touch the hardware (see main.cpp for the list)
  lib/lightcore/          the logic that needs no hardware: frames, the power budget, settings rules,
                          the stream reader (HTTP head, chunks, events), Improv packets, the reconnect
                          rules, the status report, the page's host and origin rules, the first-password
                          window, certificate dates, the drawing task's pace
  lib/WebServer/          the Arduino core's web server with limits on time and size (LGPL; see NOTICE)
  test/                   unit tests of lib/lightcore (Unity)
  data/cert/              the root certificates (tools/gen_crt_bundle.py makes the .bin from cacert.pem)
  tools/make_images.py    release files and the installer site, from a build (with ESP Web Tools, from
                          npm, checked against npm's hash)
  tools/requirements-ci.txt  PlatformIO for CI, pinned by hash
installer/index.html      the browser installer page
server/                   a stand-in for Cellarion's device routes, with a test page, and a pretend controller
```

```
cd firmware
pio test -e native                       # the unit tests (needs gcc: on Windows use WSL or Docker)
pio run -e esp32dev                      # build
python tools/make_images.py esp32dev     # dist/: the release files and dist/site/, the installer
```

The unit tests in Docker, from `firmware/` (any image with Python 3.12, gcc and PlatformIO 6.2.0; the volume keeps
PlatformIO's work out of the project's own `.pio`):

```
docker run --rm -v "$PWD:/fw" -v cl-pio-ws:/ws -e PLATFORMIO_WORKSPACE_DIR=/ws -w /fw <image> pio test -e native
```

The stand-in server's effects test changes the pulse and blink timing only on a firmware built with
`-DLIGHTS_DEV_TUNE` (add it to `build_flags`); a release ignores it. Even then nothing flashes faster than twice
a second.

To try the installer locally, serve `dist/site/` over http on `localhost` (Web Serial needs https or localhost).

**Without Cellarion: the stand-in server.** `server/` speaks the device side of the protocol and has a test page to
light LEDs, mark rows of a rack and try the effects. Node only, nothing to install:

```
cd server
npm start                     # prints the test page's address and a token
node server.js --lan          # the same, with the test page open to the home network (for a phone at the rack)
npm run sim -- --token cel_…  # a pretend controller in the terminal: no hardware needed
npm test
```

On the device's page, enter the server as `http://<the computer's address>:8787` and the token it printed.

CI (`.github/workflows/build.yml`) runs the unit tests, builds every chip and runs the stand-in server's tests on
each push. A tag `v<version>` (matching `FIRMWARE_VERSION` in `firmware/src/version.h`) also attaches the files to a
GitHub Release and publishes the installer to GitHub Pages; a tag is built without the cache of PlatformIO's
toolchains. Two settings of the repository belong with it: **tags `v*` must be protected** (only maintainers may
create them: a tag is a release and a new installer), and the **`github-pages` environment must allow deployments
from those tags**.
