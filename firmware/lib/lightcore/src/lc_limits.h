// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The limits of the lights protocol (Cellarion, docs/cellar-lights.md). They
// may grow, never shrink, so every buffer of the firmware is sized by them.
#pragma once

#include <stdint.h>

namespace lc {

const int PROTOCOL_VERSION = 1;

const uint8_t MAX_OUTPUTS = 8;       // strips on one controller
const uint16_t MAX_LEDS = 2048;      // LEDs on all outputs together
const uint8_t MAX_LAYERS = 32;
const uint16_t MAX_RANGES = 1024;    // [output, first, count] entries in one frame
const uint16_t MAX_FRAME_BYTES = 16 * 1024;
const uint16_t MAX_TTL_S = 3600;

}  // namespace lc
