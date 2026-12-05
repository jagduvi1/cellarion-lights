// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The board's BOOT button: proof that someone has the board in hand.
//
// A short press (let go before 5 s) lets the first password of the page be
// chosen (auth.h) and opens signing in again after wrong passwords.
//
// The way back from a forgotten password: while the device runs, hold BOOT
// down. The first LED shows how far it is:
//   white                 held, keep holding
//   orange, fast blink    after 5 s: let go now to clear the page password and
//                         the token (Wi-Fi, server and strips stay)
//   red, fast blink       after 15 s: let go now to erase everything, Wi-Fi too
// The device restarts after a reset.
//
// Held while the board powers up, BOOT puts the chip in its USB download mode
// (the button is a strapping pin), so the firmware never sees it then: press
// it once the device is running.
#pragma once

namespace button {

void begin();
void loop();

}  // namespace button
