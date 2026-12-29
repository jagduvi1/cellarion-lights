// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The strips: shows the current frame, the set-up signal and the strip tests.
//
// A task of its own draws the strips (about 30 times a second while
// something pulses or blinks, every 5 seconds otherwise), so a TLS handshake
// or a page being served never makes a pulse stutter. The loop composes a new
// frame into a buffer of its own and hands it over whole: a change is never
// shown half-drawn, and each strip gets one show() per draw. The task writes
// the strips without holding the lock the loop also takes, and rests after
// every round (lc::restAfterRoundMs), so long strips cannot keep the loop
// from running. The task also keeps the time: when a frame's ttl runs out the
// strips go dark, with or without a connection.
//
// Everything here is called from the loop task only.
#pragma once

#include <stdint.h>

#include "compose.h"
#include "frame.h"
#include "settings.h"
#include "signals.h"

namespace lights {

// Start dark, with these strips.
void begin(const lc::Settings &s);

// The strips, the power budget or the top brightness changed: build the
// strips again and lay the current frame out on them.
void configure(const lc::Settings &s);

// Show a frame from now for its ttl. Keeps a reference to `frame` to lay it
// out again after configure(); the caller keeps it alive and unchanged.
void show(const lc::Frame &frame);

void setSignal(lc::Signal signal);
// The BOOT button's countdown on the first LED, shown over a frame. A look
// with no colour ends it.
void setButtonLook(const lc::SignalLook &look);

struct Stats {
  bool on;
  uint16_t lit;
  float idleMa, wantMa, estMa;
  float lowerScale, upperScale;
  uint32_t secondsLeft;
};
Stats stats();

// The strip tests of the settings page. Each lights one pattern on `pin` for
// a minute, on a strip that may not be saved yet, so the owner can find its
// settings by trying. The other strips are dark meanwhile; the frame comes
// back after the test, for what is left of its time. A test that the power
// budget cannot carry next to the dark LEDs is refused.
//   CHANNELS3  bytes of three-colour LEDs: LED 1 gets the first colour byte,
//              LED 2 the second, LED 3 the third. On a strip with a white
//              LED the first three LEDs all show the same colour instead.
//   CHANNELS4  the same for four-colour LEDs (LED 4 = the fourth byte).
//   ORDER      red, green, blue (and white) in `order`, to check it.
//   ONE_LED    LED `n` (from 0) alone, to find the last one.
//   ALL        the first `n` LEDs, dim white, as far as the budget allows.
enum TestMode : uint8_t { TEST_OFF, TEST_CHANNELS3, TEST_CHANNELS4, TEST_ORDER, TEST_ONE_LED, TEST_ALL };
// `relay` (lc::NO_RELAY = none) and `relayLow` are the row's power relay,
// saved or not: the test closes it while it runs. A pin that is a saved
// relay's is refused.
// nullptr when the test is on, else what is wrong.
const char *test(TestMode mode, uint8_t pin, const char *order, uint16_t n, uint8_t relay, bool relayLow);

}  // namespace lights
