// SPDX-License-Identifier: AGPL-3.0-or-later
#include "compose.h"

#include <string.h>

#include "color.h"
#include "signals.h"

namespace lc {

float layerUnitMa(const Layer &layer, bool rgbw, const PowerSpec &power) {
  uint32_t sum;
  if (rgbw) {
    uint8_t c[4];
    toRgbw(layer.r, layer.g, layer.b, c);
    sum = (uint32_t)c[0] + c[1] + c[2] + c[3];
  } else {
    sum = (uint32_t)layer.r + layer.g + layer.b;
  }
  return sum / 255.0f * power.channelMa * (layer.level / 100.0f) * (power.maxLevel / 100.0f);
}

float stepMa(const PowerSpec &power) { return power.channelMa / 255.0f; }

float signalReserveMa(const PowerSpec &power) { return MAX_LOOK_SUM * stepMa(power); }

float roomMa(const PowerSpec &power, uint32_t darkLeds) {
  return (float)power.budgetMa - signalReserveMa(power) - darkLeds * (power.idleUa / 1000.0f);
}

uint8_t testWhiteValue(const PowerSpec &power, uint32_t darkLeds, uint16_t n, bool rgbw, uint8_t most) {
  const float room = roomMa(power, darkLeds);
  const float perValue = n * (rgbw ? 1 : 3) * stepMa(power);  // all n LEDs one value brighter
  if (room <= 0.0f || perValue <= 0.0f) return 0;
  const float v = room / perValue;
  return v >= most ? most : (uint8_t)v;
}

Fit fitBudget(float idleMa, float lowerMa, float upperMa, float budgetMa) {
  Fit fit = {1.0f, 1.0f, idleMa + lowerMa + upperMa};
  const float room = budgetMa > idleMa ? budgetMa - idleMa : 0.0f;
  if (lowerMa + upperMa <= room) return fit;
  if (LOWER_FLOOR * lowerMa + upperMa <= room) {
    // Step 1 is enough (lowerMa > 0 here, or the test above would have passed).
    fit.lower = (room - upperMa) / lowerMa;
  } else {
    // Step 2: the lower layers stay at their floor, and everything shares
    // what is left.
    const float s = room / (LOWER_FLOOR * lowerMa + upperMa);
    fit.lower = LOWER_FLOOR * s;
    fit.upper = s;
  }
  fit.estMa = idleMa + fit.lower * lowerMa + fit.upper * upperMa;
  return fit;
}

static void layout(const OutputSpec *outputs, uint8_t count, const PowerSpec &power, Scene &s) {
  if (count > MAX_OUTPUTS) count = MAX_OUTPUTS;
  s.outputCount = count;
  uint32_t at = 0;
  for (uint8_t o = 0; o < MAX_OUTPUTS; o++) {
    s.offset[o] = (uint16_t)at;
    s.rgbw[o] = o < count && outputs[o].rgbw;
    if (o >= count) continue;
    uint32_t leds = outputs[o].leds;
    if (at + leds > MAX_LEDS) leds = MAX_LEDS - at;
    at += leds;
  }
  s.offset[MAX_OUTPUTS] = (uint16_t)at;
  memset(s.top, 0, at);
  s.layerCount = 0;
  s.lit = 0;
  s.animated = false;
  s.idleMa = at * (power.idleUa / 1000.0f);
  s.wantMa = 0.0f;
  s.estMa = s.idleMa;
  s.lowerScale = 1.0f;
  s.upperScale = 1.0f;
}

void composeDark(const OutputSpec *outputs, uint8_t outputCount, const PowerSpec &power, Scene &scene) {
  layout(outputs, outputCount, power, scene);
}

void compose(const Frame &frame, const OutputSpec *outputs, uint8_t outputCount, const PowerSpec &power,
             Scene &s) {
  layout(outputs, outputCount, power, s);
  s.layerCount = frame.layerCount;
  for (uint8_t k = 0; k < frame.layerCount; k++) {
    s.layers[k] = frame.layers[k];
    s.scale[k] = 1.0f;
    s.visible[k] = 0;
  }

  // Paint in order: the ranges are stored layer by layer, so a later layer
  // overwrites an earlier one.
  for (uint16_t i = 0; i < frame.rangeCount; i++) {
    const Range &r = frame.ranges[i];
    if (r.output >= s.outputCount || r.layer >= s.layerCount) continue;
    const uint16_t begin = s.offset[r.output];
    const uint16_t length = s.offset[r.output + 1] - begin;
    if (r.first >= length) continue;
    uint32_t end = (uint32_t)r.first + r.count;
    if (end > length) end = length;
    memset(s.top + begin + r.first, r.layer + 1, end - r.first);
  }

  uint16_t onRgb[MAX_LAYERS] = {0};
  uint16_t onRgbw[MAX_LAYERS] = {0};
  for (uint8_t o = 0; o < s.outputCount; o++) {
    for (uint16_t i = s.offset[o]; i < s.offset[o + 1]; i++) {
      const uint8_t t = s.top[i];
      if (!t) continue;
      if (s.rgbw[o]) onRgbw[t - 1]++;
      else onRgb[t - 1]++;
    }
  }

  int topLayer = -1;
  for (uint8_t k = 0; k < s.layerCount; k++) {
    s.visible[k] = onRgb[k] + onRgbw[k];
    s.lit += s.visible[k];
    if (s.visible[k]) {
      topLayer = k;
      if (s.layers[k].effect != STEADY) s.animated = true;
    }
  }
  if (topLayer < 0) return;

  float unitRgb[MAX_LAYERS], unitRgbw[MAX_LAYERS];
  float lowerMa = 0.0f, upperMa = 0.0f;
  uint32_t coloured = 0;  // lit LEDs whose colour is not black
  const uint8_t upperLevel = s.layers[topLayer].level;
  for (uint8_t k = 0; k < s.layerCount; k++) {
    const Layer &l = s.layers[k];
    unitRgb[k] = layerUnitMa(l, false, power);
    unitRgbw[k] = layerUnitMa(l, true, power);
    const float drawMa = onRgb[k] * unitRgb[k] + onRgbw[k] * unitRgbw[k];
    if (l.level >= upperLevel) upperMa += drawMa;
    else lowerMa += drawMa;
    if (l.r || l.g || l.b) coloured += s.visible[k];
  }
  // Kept aside, as the top of compose.h says: the first LED's signal, and
  // each lit LED's lowest step.
  const float step = stepMa(power);
  const float aside = signalReserveMa(power) + coloured * step;
  const Fit fit = fitBudget(s.idleMa + aside, lowerMa, upperMa, (float)power.budgetMa);
  for (uint8_t k = 0; k < s.layerCount; k++) s.scale[k] = s.layers[k].level >= upperLevel ? fit.upper : fit.lower;
  s.lowerScale = fit.lower;
  s.upperScale = fit.upper;
  s.wantMa = lowerMa + upperMa;

  // The estimate: each lit LED draws its share of the light, or its lowest
  // step when that is more (a dark layer, scale 0, draws nothing).
  float est = s.idleMa;
  for (uint8_t k = 0; k < s.layerCount; k++) {
    const Layer &l = s.layers[k];
    if (!(l.r || l.g || l.b) || s.scale[k] <= 0.0f) continue;
    const float rgb = s.scale[k] * unitRgb[k], rgbw = s.scale[k] * unitRgbw[k];
    est += onRgb[k] * (rgb > step ? rgb : step) + onRgbw[k] * (rgbw > step ? rgbw : step);
  }
  s.estMa = est;
}

}  // namespace lc
