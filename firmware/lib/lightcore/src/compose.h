// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From a frame to what each LED shows, and the power budget.
//
// compose() lays a frame onto the strips the device has: for every LED, the
// layer that is on top there (a later layer wins). Ranges past the end of a
// strip, and outputs the device does not have, are ignored.
//
// The power budget. Each LED draws `idleUa` while dark, and each colour
// channel adds up to `channelMa` at full; pulse and blink count at their
// brightest. When a frame would draw more than the budget, it is dimmed in
// this order:
//
//   1. The layers under the top layer that are dimmer than it (a rack view
//      under a found bottle) are dimmed together, down to a tenth of their
//      brightness, while the top layer stays as it is.
//   2. If that is not enough, everything is dimmed together until it fits.
//
// The top layer is the last layer of the frame that lights an LED here. Layers
// at its level or brighter count with it, so a rack view without a found
// bottle (all its colours at one level) is dimmed evenly and its colours keep
// their likeness. When the dark LEDs alone draw the whole budget, nothing is
// lit.
//
// Two things are kept aside from the budget before the frame is fitted:
//   - one LED at the brightest set-up or BOOT signal (signals.h), which the
//     first LED may show over a frame;
//   - one lowest step (a colour at 1 of 255) for every lit LED: a dimmed LED
//     is held at that step rather than going dark (effects.h), which the
//     sums above would not see.
// Colours are rounded down when dimmed. So what the strips draw at any moment
// of any effect never passes the budget (test_power checks it LED by LED).
#pragma once

#include <stdint.h>

#include "frame.h"
#include "lc_limits.h"

namespace lc {

struct OutputSpec {
  uint16_t leds;
  bool rgbw;
};

struct PowerSpec {
  uint32_t budgetMa;   // the most all strips together may draw
  uint16_t idleUa;     // one dark LED, µA
  uint8_t channelMa;   // one colour channel of one LED at full, mA
  uint8_t maxLevel;    // the owner's top brightness, 1 to 100
};

const float LOWER_FLOOR = 0.1f;

struct Scene {
  uint8_t outputCount;
  uint16_t offset[MAX_OUTPUTS + 1];  // output o owns top[offset[o] .. offset[o + 1])
  bool rgbw[MAX_OUTPUTS];
  uint8_t layerCount;
  Layer layers[MAX_LAYERS];
  float scale[MAX_LAYERS];     // power-budget factor of each layer
  uint16_t visible[MAX_LAYERS];
  uint16_t lit;                // LEDs with a layer on top
  bool animated;               // a visible layer pulses or blinks
  float idleMa;                // the dark LEDs
  float wantMa;                // the light, before the budget
  float estMa;                 // dark LEDs + light, after the budget
  float lowerScale, upperScale;
  uint8_t top[MAX_LEDS];       // 0 = dark, k + 1 = layer k is on top
};

// What one LED of a layer draws at its brightest, above dark, in mA.
float layerUnitMa(const Layer &layer, bool rgbw, const PowerSpec &power);

// One colour of one LED at its lowest step, in mA.
float stepMa(const PowerSpec &power);

// What the first LED's signals may draw (MAX_LOOK_SUM), in mA.
float signalReserveMa(const PowerSpec &power);

// What lit LEDs may draw above dark while `darkLeds` LEDs are on the strips:
// the budget less the signal reserve and the dark LEDs. Negative when even
// the dark LEDs do not fit.
float roomMa(const PowerSpec &power, uint32_t darkLeds);

// The strip test that lights the first `n` LEDs dim white: the colour value
// (1 to `most`) that keeps it inside roomMa(), 0 when even 1 does not fit.
// A white LED draws one channel, a three-colour LED three.
uint8_t testWhiteValue(const PowerSpec &power, uint32_t darkLeds, uint16_t n, bool rgbw, uint8_t most);

struct Fit {
  float lower;  // factor for the layers dimmed first
  float upper;  // factor for the top layer and those at its level
  float estMa;
};

// Steps 1 and 2 of the rule above, on the sums alone.
Fit fitBudget(float idleMa, float lowerMa, float upperMa, float budgetMa);

void compose(const Frame &frame, const OutputSpec *outputs, uint8_t outputCount, const PowerSpec &power,
             Scene &scene);

// A scene with nothing lit, for the given strips.
void composeDark(const OutputSpec *outputs, uint8_t outputCount, const PowerSpec &power, Scene &scene);

}  // namespace lc
