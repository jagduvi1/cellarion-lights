// SPDX-License-Identifier: AGPL-3.0-or-later
#include "color.h"

#include <string.h>

namespace lc {

static const char COLOURS[] = "RGBW";

uint16_t neoTypeForOrder(const char *order) {
  if (!order) return 0xFFFF;
  const size_t n = strlen(order);
  if (n != 3 && n != 4) return 0xFFFF;
  int at[4] = {-1, -1, -1, -1};  // R, G, B, W
  for (size_t i = 0; i < n; i++) {
    const char c = order[i] >= 'a' && order[i] <= 'z' ? (char)(order[i] - 32) : order[i];
    const char *p = strchr(COLOURS, c);
    if (!p || c == '\0') return 0xFFFF;
    const int which = (int)(p - COLOURS);
    if (at[which] >= 0) return 0xFFFF;  // a colour named twice
    at[which] = (int)i;
  }
  if (at[0] < 0 || at[1] < 0 || at[2] < 0) return 0xFFFF;
  if (n == 4 && at[3] < 0) return 0xFFFF;
  // Adafruit: (white << 6) | (red << 4) | (green << 2) | blue; for a strip
  // without white, white sits on red.
  const int w = n == 4 ? at[3] : at[0];
  return (uint16_t)((w << 6) | (at[0] << 4) | (at[1] << 2) | at[2]);
}

bool isRgbwOrder(const char *order) { return isOrder(order) && strlen(order) == 4; }

void toRgbw(uint8_t r, uint8_t g, uint8_t b, uint8_t out[4]) {
  uint8_t w = r < g ? r : g;
  if (b < w) w = b;
  out[0] = (uint8_t)(r - w);
  out[1] = (uint8_t)(g - w);
  out[2] = (uint8_t)(b - w);
  out[3] = w;
}

}  // namespace lc
