// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A frame: everything one controller must show right now.
//
//   { rev, ttl, layers: [{ color, effect, level, leds: [[output, first, count]] }] }
//
// Layers are painted in order; a later one wins where two overlap. `ttl` is
// seconds from when the frame arrives. Fields this firmware does not know are
// ignored, an effect it does not know is shown as steady, and LEDs it does not
// have are ignored (that last part happens in compose.h, so a frame can be
// laid out again when the strips change).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lc_limits.h"

namespace lc {

enum Effect : uint8_t { STEADY = 0, PULSE = 1, BLINK = 2 };

struct Layer {
  uint8_t r, g, b;
  uint8_t level;   // 1 to 100
  uint8_t effect;  // Effect
};

struct Range {
  uint8_t layer;  // index into Frame::layers
  uint8_t output;
  uint16_t first;
  uint16_t count;
};

// Pulse and blink timing sent by the stand-in server's effects test only.
// Cellarion does not send it; 0 keeps the firmware's own value. Read only
// inside the limits of effects.h, and only a firmware built with
// LIGHTS_DEV_TUNE uses it (lights.cpp).
struct Tune {
  uint16_t pulseMs;
  uint16_t blinkMs;
  uint8_t pulseMinPct;  // 0 to 100; 255 = not given
};

struct Frame {
  long rev;
  uint16_t ttlS;
  uint8_t layerCount;
  uint16_t rangeCount;
  uint16_t skipped;  // layers and ranges left out because they broke the protocol
  Tune tune;
  Layer layers[MAX_LAYERS];
  Range ranges[MAX_RANGES];
};

// Reads one frame. False when the text is not JSON or has no list of layers;
// `out` is then left as it was. A layer or a range that breaks the protocol
// is left out and counted in `skipped`; the rest of the frame is shown.
bool parseFrame(const char *json, size_t length, Frame &out);

// "FF8000" → 255, 128, 0. Exactly six hex digits.
bool parseHexColor(const char *text, uint8_t &r, uint8_t &g, uint8_t &b);

}  // namespace lc
