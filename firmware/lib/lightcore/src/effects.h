// SPDX-License-Identifier: AGPL-3.0-or-later
//
// How bright an effect is at a moment, and how a colour is dimmed.
//
// The protocol leaves the timing of pulse and blink open in its first
// version; these are the firmware's own. A pulse breathes between a share of
// full and full along a cosine; a blink is on for half its period.
//
// Light that flashes more than about three times a second can bring on a
// seizure in people with photosensitive epilepsy. Whatever the timing comes
// from, no effect repeats more than twice a second (MIN_PERIOD_MS), and a
// pulse never dims below MIN_PULSE_LOW_PCT of its brightness.
#pragma once

#include <stdint.h>

namespace lc {

struct EffectTiming {
  uint16_t pulseMs;
  uint8_t pulseMinPct;
  uint16_t blinkMs;
};

const EffectTiming DEFAULT_TIMING = {1600, 35, 800};

const uint16_t MIN_PERIOD_MS = 500;   // 2 Hz
const uint8_t MIN_PULSE_LOW_PCT = 20;

// `t` brought inside the limits above (a period of 0 takes the default).
EffectTiming safeTiming(const EffectTiming &t);

// 0..1 for an effect at time `nowMs`, by safeTiming(t).
float effectFactor(uint8_t effect, uint32_t nowMs, const EffectTiming &t);

// Scale `n` channels by `factor`, rounding down, so a dimmed colour never
// draws more than the power budget counted for it. A lit colour that would
// round to nothing keeps its strongest channel at the lowest step, so a
// dimmed LED never vanishes (compose.h counts that step); a factor of 0 is
// dark.
void scaleChannels(const uint8_t *in, uint8_t n, float factor, uint8_t *out);

}  // namespace lc
