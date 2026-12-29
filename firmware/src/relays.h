// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Power relays: a GPIO per strip that switches the strip's power. A relay
// closes while its strips have something to show (a lit LED, a signal on the
// first LED, a test) and opens OFF_MS after they go dark, so the dark picture
// reaches the LEDs before the power goes. Strips may share a relay.
//
// Called from the render task only.
#pragma once

#include <stdint.h>

namespace relays {

// How long the strip's supply needs to come up before data is sent.
const uint32_t SETTLE_MS = 150;

// `relay[o]` is the GPIO of output o's relay (lc::NO_RELAY = none); `need[o]`
// says output o must have power now. `low`: the relays close on a low signal.
// Closes and opens relays, and lets go of pins no longer used. True when a
// relay just closed (wait SETTLE_MS before drawing).
bool update(uint32_t now, const uint8_t *relay, uint8_t count, bool low, const bool *need);

// Whether the strip that `relay` powers has power now: no relay (lc::NO_RELAY)
// means always. Never send data to a strip that has none: its LEDs would try
// to draw current through the data line.
bool powered(uint8_t relay);

}  // namespace relays
