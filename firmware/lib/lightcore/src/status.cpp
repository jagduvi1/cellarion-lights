// SPDX-License-Identifier: AGPL-3.0-or-later
#include "status.h"

#include <ArduinoJson.h>

namespace lc {

static float round3(float v) { return (float)(long)(v * 1000.0f + 0.5f) / 1000.0f; }

size_t buildStatus(const StatusInfo &s, bool homeServer, char *out, size_t size) {
  JsonDocument doc;
  doc["protocol"] = PROTOCOL_VERSION;
  doc["firmware"] = s.firmware;
  JsonArray outputs = doc["outputs"].to<JsonArray>();
  for (uint8_t o = 0; o < s.outputCount && o < MAX_OUTPUTS; o++) {
    JsonObject output = outputs.add<JsonObject>();
    output["leds"] = s.leds[o];
    output["kind"] = s.rgbw[o] ? "rgbw" : "rgb";
  }
  doc["budgetMa"] = s.budgetMa;
  doc["rssi"] = s.rssi;
  doc["uptimeS"] = s.uptimeS;
  doc["heap"] = s.heap;
  doc["minHeap"] = s.minHeap;
  doc["lastError"] = s.lastError ? s.lastError : "";
  doc["frames"] = s.frames;
  doc["reconnects"] = s.reconnects;
  doc["lit"] = s.lit;
  doc["estMa"] = (long)(s.estMa + 0.5f);
  doc["scale"] = round3(s.scale);
  doc["lowerScale"] = round3(s.lowerScale);
  doc["upperScale"] = round3(s.upperScale);
  if (homeServer) {
    doc["ip"] = s.ip;
    doc["pin"] = s.pin;
    doc["order"] = s.order;
    doc["maxLevel"] = s.maxLevel;
  }
  if (measureJson(doc) + 1 > size) return 0;
  return serializeJson(doc, out, size);
}

}  // namespace lc
