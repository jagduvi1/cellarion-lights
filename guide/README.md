# Build guide: lights behind your bottles

Put an LED strip behind the bottles of a wine rack, add a small ESP32 board, and Cellarion can show you where a bottle is: tap "Show in cellar" on a bottle and its place in the rack lights up. The rack's colour views (wine type, drink window, bottle age, your rating) and the rack search can be shown on the LEDs too.

The board talks to Cellarion directly. You do not need Home Assistant or any other hub.

This guide is for anyone who can follow a wiring picture. Soldering helps, but a build with plug-in wires works too.

---

## 1. How it works

- **Cellarion decides what lights up.** It knows your racks, your bottles and which LED sits behind which place.
- **The board only shows light.** Cellarion sends it "these LEDs, this colour, for this long". No wine data ever reaches the board.
- **Everything goes dark on its own.** A found bottle stays lit for 3 minutes, a colour view for 5.
- **The board keeps a power limit.** It dims the light so it never draws more current than you told it the power supply can give.

---

## 2. Parts

Any common shop works. All parts are sold by EU shops such as AZ-Delivery, Berrybase, Reichelt, Electrokit or Kjell & Company.

| Part | What to look for |
|---|---|
| **ESP32 board** | A classic ESP32 board (ESP32-WROOM-32 module), for example an "ESP32 D1 Mini" or an "ESP32 DevKit". Not an ESP8266, and not an ESP32-S2, S3, C3 or C6 (the firmware is built for the classic ESP32). |
| **LED strip** | **Addressable**, 5 V, one data wire: WS2812B, WS2813 or SK6812 (also the four-colour SK6812 RGBW). 30 or 60 LEDs per metre both work. An ordinary uncoated strip (IP20) does fine in a normal cellar: the reference strip has been in one for two years. Take the silicone-coated version (IP65) only where water condenses or drips. The coated kind is harder to solder, and its glue holds less well, so it needs clips. |
| **USB charger** | 5 V, **2 A or more**. A real wall charger, not a computer's USB port. |
| **USB cable** | A short, good one. A thin or long cable loses voltage and the board can fail to start its Wi-Fi. |
| **Three wires** | To join the strip to the board. Many strips come with a 3-pin plug and loose wire ends. |
| Resistor 330 Ω | In the data wire, at the strip end. Protects the first LED. Recommended, not required: with a data wire of a few centimetres a strip usually works without it. |
| Capacitor 1000 µF, 6.3 V or more | Across +5 V and GND where the strip starts. Takes the jolt when power is plugged in. Recommended. |
| Optional: small box | For the board, if the cellar is damp. |

**Strips that do not work:** plain RGB strips where all LEDs show the same colour ("analog" strips, four wires: 12V, R, G, B). They cannot point at one bottle.

**12 V strips** (WS2815, WS2811) work with the same firmware but need their own 12 V supply (way D below).

---

## 3. Plan your rack

1. **Count the places.** Cellarion supports racks of the type *grid* and *shelf* (one bottle deep) for lights.
2. **Choose how the strip runs.** The simplest is one strip that **snakes** back and forth, row by row. One strip per row, chained or each on its own pin, also works (see section 9).
3. **Check the LEDs per place.** A bottle place is about 9 to 10 cm wide. With 30 LEDs per metre that is about 3 LEDs per place, with 60 per metre about 6. Cellarion lights 1, 2 or 3 LEDs in the middle of each place; you choose how many when you set it up.
4. **Find the strip's input end.** The strip has a small arrow and the letters **DIN** (data in) at the input end, **DO** (data out) at the other. The board connects to the DIN end.

---

## 4. Power: choose one way

LEDs need more current than you might think, and a USB board can only pass so much. The firmware keeps a **power budget**: before it shows anything it adds up what the LEDs would draw and dims them until it fits. You tell it which way you built, and it can then never overload the board.

| Way | How | Light available | Good for |
|---|---|---|---|
| **A. Through the board** | Charger → board's USB → board's **5V** pin → strip | about 0.5 A | Most racks. The simplest build. Finding a bottle is bright; a whole-rack colour view is dim. |
| **B. Split** | Charger → a split: 5 V goes straight to the strip **and** to the board | the charger's rating, e.g. 2 A | Big racks, brighter colour views. Still one charger. |
| **C. Own 5 V supply** | A 5 V power supply feeds the strip, and the board through its 5V pin | the supply's rating, less a margin | Long strips, full-rack views at higher brightness |
| **D. 12 V strip** | A 12 V supply feeds the strip; the board on its own USB charger or a 12 V → 5 V converter | the supply's rating, less a margin | 12 V strips only |

What we learned on the first real rack:

- **Power the board first.** On our test rack the strip had its own USB cable, spliced by hand onto its power wires, and the board was fed through the strip. The board never got onto Wi-Fi. With the charger plugged into the **board's own USB socket** (way A) it connected in seconds. The thin hand-made splice could not carry the current when the board's radio started. If you build way B, use proper wire (0.5 mm² or thicker) and solid joints.
- **Dark LEDs still draw about 1 mA each.** 150 dark LEDs take about 0.15 A before anything is lit. The firmware counts that in.
- **Never feed the strip from the 3.3V pin.**
- **Ground is always shared** between the supply, the board and the strip.
- **Two power sources:** if the strip has its own supply (way C or D) and the board's USB is plugged in at the same time, do **not** join the supply's +5 V to the board's 5V pin. Join only GND and the data wire.
- **Long strips need power at both ends** (or every few metres), or the far end turns dim and reddish.

---

## 5. Wiring

Way A, the reference build:

```
 USB charger 5 V, 2 A
        │  USB cable
        ▼
 ┌─────────────┐
 │   ESP32     │ 5V  ──────────────────────────►  strip +5V
 │   board     │ GND ──────────────────────────►  strip GND
 │             │ GPIO16 ──[ 330 Ω ]────────────►  strip DIN
 └─────────────┘
       1000 µF capacitor across +5V and GND where the strip starts
       (the stripe on the capacitor marks its minus leg: that goes to GND)
```

- **Data goes to GPIO 16.** It is the firmware's default, so there is nothing to change. Another pin can be chosen on the device's page.
- **Avoid GPIO 0, 2, 12 and 15** for data. The board reads them while it starts, and a strip on them can stop it from starting.
- The pin names are printed on the board, often on the back. On boards with two rows of pins on each side, check which row is which before you plug in.
- Check the wire colours against the print on the strip (**+5V**, **DIN**, **GND**), not against what the colours "should" be. Strip makers do not agree on colours.

---

## 6. Install the firmware

1. Open the installer page (linked from the [project page](../README.md)) in **Chrome or Edge** on a computer. Other browsers cannot talk to USB devices.
2. Connect the board to the computer with a USB cable. Unplug the strip's wires first if the strip has its own power.
3. Press **Connect**, pick the board's port, and press **Install**. It takes about a minute.
   - No port shows up? The board's USB chip needs a driver. Common chips are the CP210x (Silicon Labs) and the CH340; install the driver from the chip maker's site and try again.
4. When it is done, the page offers to **connect the board to your Wi-Fi**. Pick your network and type its password.
   - If you skip that, the board opens its own Wi-Fi network called **cellarion-lights**. Join it with a phone and a set-up page opens.

---

## 7. Set up the board

Open the board's own page. Its address is shown at the end of the install (or find it in your router's list of devices).

1. **Choose a password for the page.** Anyone on your home network can reach the page, so it asks for this password from now on. First it asks you to press the board's **BOOT** button once (the small button next to the USB socket), within 15 minutes of the board starting: that way only someone with the board in hand can choose the password. Missed it? Unplug the board, plug it in again, and press BOOT when the page asks.
2. **Find out your strip:** the page lights the first LEDs and asks what you see.
   - "Which colour is the first LED?" gives the colour order.
   - "Do you see three colours, or four?" tells a normal strip from an RGBW strip.
   - Move the slider until the **last** LED lights. That is the number of LEDs.
3. **Say how it is powered** (way A, B, C or D from section 4). That sets the power budget. Way A is the default.
4. **Top brightness.** In a dark cellar LEDs look far brighter than in daylight. Start low.
5. **Power relay (only if you have one).** Some boards have a relay that switches the strips' power. Choose its GPIO in the strip's row under *LED strips*, and tick *The relays close on a low signal* if it closes when the pin goes low. The strips then have power only while something is lit, so dark strips draw nothing. The strip tests under *Find your strip's settings* close the relay chosen in the strip's row while they run, saved or not. Something wrong? Open *Device log* at the bottom of the page.

---

## 8. Connect it to Cellarion

1. In Cellarion, go to **Settings → Light controllers** (in the "AI & connections" group) and press **Add controller**. Give it a name and choose the cellar it lights. Cellarion asks for your account password.
2. Cellarion shows the controller's **token once**. Copy it.
3. On the board's page, fill in the **server address** (for example `https://cellarion.app`, or your own server) and paste the **token**. Save.
4. Back in Cellarion, the controller shows **Connected**. Press **Test lights**: the first three LEDs of each strip pulse green for 30 seconds.

The token is never shown again, on either side. If you lose it, remove the controller in Cellarion and add it again.

---

## 9. Map the LEDs to the places

Cellarion needs to know which LED sits behind which place. You show it with a few taps; it works out the rest.

1. Open the rack in Cellarion: **Racks**, choose the rack, then the **⋮** menu → **Set up lights…**
2. Choose the controller, the strip, and the **LEDs for each bottle** (1, 2, 3, or Automatic).
3. Move the slider: one LED lights on the strip. Find the LED behind the **first place** of row 1 and press **First**; then the LED behind the **last place** of row 1 and press **Last**.
4. Do the same for **row 2** and for the **last row**.
5. Press **Guess the other rows.** Cellarion spreads the rest out evenly, following the way the strip snakes.
6. **Walk through the places.** Each place lights in turn. If one sits a little off, **Nudge** it by one LED.
7. **Save.**

On our 7 × 7 test rack, the guess from rows 1, 2 and 7 put every one of the 49 places on the right LED.

If you change the rack later (more rows, a different numbering), the map is marked as changed and stays dark until you set it up again.

**More than one strip:** a strip per row works, chained (the end of one row wired to the start of the next) or each on its own data pin. A board drives up to 8 strips on their own pins. A dead LED in a chain stops everything after it; separate pins avoid that on a large rack.

---

## 10. Use it

- **Show in cellar:** on a bottle's page. Its place pulses for 3 minutes.
- **Show on lights:** a switch above the rack. The rack's colour view, or only the bottles the search found, shows on the LEDs for 5 minutes.
- Drink or move a lit bottle and its light goes out at once.
- Everyone who shares the cellar can light bottles. Only the controller's owner sets it up.

---

## 11. When something is wrong

**During set-up** the first LED tells you what is wrong. The colours are listed on the [project page](../README.md). In normal use the strip shows nothing but what Cellarion asks for.

| What you see | What to try |
|---|---|
| The board does not join Wi-Fi when the strip is connected, but does without it | The power path is too weak. Feed the board through its own USB socket (way A), or use thicker wire for the split. |
| Wi-Fi drops, or an update from the page fails halfway | The signal is weak where the board sits. Move the board, or the access point; update over the USB cable instead. |
| Wrong colours (you asked for red and see green) | The colour order is wrong. Run the strip test on the board's page again. |
| The first LED flickers or shows random colours | Add the 330 Ω resistor on the data wire, keep the data wire short, check that GND is shared. If it still flickers: a level shifter (74AHCT125) on the data wire. |
| The far end of a long strip is dim and reddish | Feed power at both ends. |
| The board restarts when many LEDs light | The power budget is set too high for the way it is built. Choose the right way on the board's page. |
| A place lights one LED off | Open **Set up lights…** and nudge that place. |
| Cellarion says "changed since set-up" | The rack's shape or numbering changed. Run **Set up lights…** again. |

---

## Licence

This guide and its pictures are licensed under [Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0)](https://creativecommons.org/licenses/by-sa/4.0/). You may copy, change and share it, also commercially, as long as you name the source and share your version under the same licence.

The firmware is licensed separately, under the AGPL-3.0 (see the project's `LICENSE`).
