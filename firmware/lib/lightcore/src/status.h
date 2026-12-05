// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The status report: POST /api/lights/status.
//
// Cellarion keeps `firmware`, `outputs`, `budgetMa` and `rssi` and ignores
// fields it does not know; the rest helps whoever reads the device's state
// (heap, the last error, what the power budget did). The address of the
// device and its pins go only to a server on the home network (plain http),
// where the stand-in server's test page shows them; never to a server on the
// internet. The body stays far below the server's 4 kB limit.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lc_limits.h"

namespace lc {

struct StatusInfo {
  const char *firmware;
  uint8_t outputCount;
  uint16_t leds[MAX_OUTPUTS];
  bool rgbw[MAX_OUTPUTS];
  uint16_t budgetMa;
  int rssi;
  uint32_t uptimeS;
  uint32_t heap;
  uint32_t minHeap;
  const char *lastError;  // "" when none
  uint32_t frames;
  uint32_t reconnects;
  uint16_t lit;
  float estMa;
  float scale;      // the light drawn after the budget, as a share of before
  float lowerScale;
  float upperScale;
  // Home network only.
  const char *ip;
  uint8_t pin;
  const char *order;
  uint8_t maxLevel;
};

// The JSON body, written into `out`. Returns its length, 0 when it did not fit.
size_t buildStatus(const StatusInfo &s, bool homeServer, char *out, size_t size);

}  // namespace lc
