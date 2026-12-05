// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Colours on the wire. A frame says red, green and blue; a strip wants its own
// order of colours, and some strips have a white LED beside the three.
#pragma once

#include <stdint.h>

namespace lc {

// "GRB", "RGBW", "WRGB"…: any order of R, G, B, or of R, G, B and W. Case is
// ignored. Returns the type word of the Adafruit NeoPixel library for an
// 800 kHz strip (the offsets of white, red, green and blue in the bytes of
// one LED), or 0xFFFF when it is not an order.
uint16_t neoTypeForOrder(const char *order);

inline bool isOrder(const char *order) { return neoTypeForOrder(order) != 0xFFFF; }

// An order with a white LED (four letters).
bool isRgbwOrder(const char *order);

// Red, green and blue for a strip with a white LED: the part all three share
// goes to the white LED, which gives a cleaner white and draws a third.
void toRgbw(uint8_t r, uint8_t g, uint8_t b, uint8_t out[4]);

}  // namespace lc
