// SPDX-License-Identifier: AGPL-3.0-or-later
#include "frame.h"

#include <ArduinoJson.h>
#include <string.h>

#include "effects.h"

namespace lc {

static int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseHexColor(const char *text, uint8_t &r, uint8_t &g, uint8_t &b) {
  if (!text || strlen(text) != 6) return false;
  uint8_t v[3];
  for (int i = 0; i < 3; i++) {
    const int hi = hexDigit(text[2 * i]);
    const int lo = hexDigit(text[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    v[i] = (uint8_t)(hi * 16 + lo);
  }
  r = v[0];
  g = v[1];
  b = v[2];
  return true;
}

// A whole number in [lo, hi], or false.
static bool wholeIn(JsonVariantConst v, long lo, long hi, long &out) {
  if (!v.is<long>()) return false;
  const long n = v.as<long>();
  if (n < lo || n > hi) return false;
  out = n;
  return true;
}

static uint8_t effectOf(JsonVariantConst v) {
  const char *name = v.as<const char *>();
  if (!name) return STEADY;
  if (strcmp(name, "pulse") == 0) return PULSE;
  if (strcmp(name, "blink") == 0) return BLINK;
  return STEADY;  // "steady", and every effect this firmware does not know
}

static uint8_t levelOf(JsonVariantConst v) {
  if (v.isNull()) return 100;
  long n = 100;
  if (v.is<long>()) {
    n = v.as<long>();
  } else if (v.is<float>()) {
    // Compared as a float first: a huge value (1e30) does not fit a long.
    const float f = v.as<float>();
    n = f < 1.0f ? 1 : f > 100.0f ? 100 : (long)(f + 0.5f);
  }
  if (n < 1) n = 1;
  if (n > 100) n = 100;
  return (uint8_t)n;
}

bool parseFrame(const char *json, size_t length, Frame &out) {
  JsonDocument doc;
  if (deserializeJson(doc, json, length)) return false;
  JsonArrayConst layers = doc["layers"].as<JsonArrayConst>();
  if (layers.isNull()) return false;

  out.rev = doc["rev"] | 0L;
  long ttl = 0;
  if (doc["ttl"].is<long>()) ttl = doc["ttl"].as<long>();
  if (ttl < 0) ttl = 0;
  if (ttl > MAX_TTL_S) ttl = MAX_TTL_S;
  out.ttlS = (uint16_t)ttl;
  out.layerCount = 0;
  out.rangeCount = 0;
  out.skipped = 0;

  for (JsonVariantConst lv : layers) {
    JsonObjectConst layer = lv.as<JsonObjectConst>();
    Layer l = {0, 0, 0, 100, STEADY};
    JsonArrayConst ranges = layer["leds"].as<JsonArrayConst>();
    if (out.layerCount >= MAX_LAYERS || layer.isNull() || ranges.isNull() ||
        !parseHexColor(layer["color"].as<const char *>(), l.r, l.g, l.b)) {
      out.skipped++;
      continue;
    }
    l.level = levelOf(layer["level"]);
    l.effect = effectOf(layer["effect"]);
    const uint8_t index = out.layerCount++;
    out.layers[index] = l;

    for (JsonVariantConst rv : ranges) {
      JsonArrayConst range = rv.as<JsonArrayConst>();
      long output, first, count;
      const bool ok = out.rangeCount < MAX_RANGES && !range.isNull() && range.size() == 3 &&
                      wholeIn(range[0], 0, MAX_OUTPUTS - 1, output) && wholeIn(range[1], 0, MAX_LEDS - 1, first) &&
                      wholeIn(range[2], 1, MAX_LEDS, count) && first + count <= MAX_LEDS;
      if (!ok) {
        out.skipped++;
        continue;
      }
      Range &r = out.ranges[out.rangeCount++];
      r.layer = index;
      r.output = (uint8_t)output;
      r.first = (uint16_t)first;
      r.count = (uint16_t)count;
    }
  }

  out.tune = {0, 0, 255};
  JsonObjectConst tune = doc["tune"].as<JsonObjectConst>();
  if (!tune.isNull()) {
    long v;
    // Only inside the limits of effects.h: never faster than twice a second,
    // never a pulse deeper than to MIN_PULSE_LOW_PCT.
    if (wholeIn(tune["pulseMs"], MIN_PERIOD_MS, 10000, v)) out.tune.pulseMs = (uint16_t)v;
    if (wholeIn(tune["blinkMs"], MIN_PERIOD_MS, 10000, v)) out.tune.blinkMs = (uint16_t)v;
    if (wholeIn(tune["pulseMin"], MIN_PULSE_LOW_PCT, 100, v)) out.tune.pulseMinPct = (uint8_t)v;
  }
  return true;
}

}  // namespace lc
