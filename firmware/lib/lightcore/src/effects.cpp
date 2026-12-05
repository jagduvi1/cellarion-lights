// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effects.h"

#include <math.h>

#include "frame.h"

namespace lc {

EffectTiming safeTiming(const EffectTiming &t) {
  EffectTiming s = t;
  if (!s.pulseMs) s.pulseMs = DEFAULT_TIMING.pulseMs;
  if (!s.blinkMs) s.blinkMs = DEFAULT_TIMING.blinkMs;
  if (s.pulseMs < MIN_PERIOD_MS) s.pulseMs = MIN_PERIOD_MS;
  if (s.blinkMs < MIN_PERIOD_MS) s.blinkMs = MIN_PERIOD_MS;
  if (s.pulseMinPct < MIN_PULSE_LOW_PCT) s.pulseMinPct = MIN_PULSE_LOW_PCT;
  if (s.pulseMinPct > 100) s.pulseMinPct = 100;
  return s;
}

float effectFactor(uint8_t effect, uint32_t nowMs, const EffectTiming &timing) {
  if (effect != PULSE && effect != BLINK) return 1.0f;
  const EffectTiming t = safeTiming(timing);
  if (effect == PULSE) {
    const float phase = (float)(nowMs % t.pulseMs) / (float)t.pulseMs;
    const float low = t.pulseMinPct / 100.0f;
    return low + (1.0f - low) * (0.5f - 0.5f * cosf(2.0f * 3.14159265f * phase));
  }
  return (nowMs % t.blinkMs) < t.blinkMs / 2u ? 1.0f : 0.0f;
}

void scaleChannels(const uint8_t *in, uint8_t n, float factor, uint8_t *out) {
  bool any = false;
  uint8_t strongest = 0;
  for (uint8_t i = 0; i < n; i++) {
    const float v = in[i] * factor;
    out[i] = v >= 255.0f ? 255 : v > 0.0f ? (uint8_t)v : 0;
    if (out[i]) any = true;
    if (in[i] > in[strongest]) strongest = i;
  }
  if (!any && factor > 0.0f && in[strongest] > 0) out[strongest] = 1;
}

}  // namespace lc
