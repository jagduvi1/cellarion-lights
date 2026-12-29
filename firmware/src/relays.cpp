// SPDX-License-Identifier: AGPL-3.0-or-later
#include "relays.h"

#include <Arduino.h>
#include <driver/gpio.h>

#include "settings.h"

namespace relays {

static const uint32_t OFF_MS = 2000;
static const uint8_t GPIO_N = 49;  // GPIO numbers on the chips this builds for are below this

struct Pin {
  bool driven, on, low;
  uint32_t wantedAt;
};
static Pin pins[GPIO_N];

static void write(uint8_t pin, bool on, bool low) { digitalWrite(pin, on != low ? HIGH : LOW); }

bool powered(uint8_t relay) { return relay == lc::NO_RELAY || (relay < GPIO_N && pins[relay].on); }

bool update(uint32_t now, const uint8_t *relay, uint8_t count, bool low, const bool *need) {
  bool wantOn[GPIO_N] = {};
  bool used[GPIO_N] = {};
  for (uint8_t o = 0; o < count; o++) {
    const uint8_t p = relay[o];
    if (p == lc::NO_RELAY) continue;
    used[p] = true;
    wantOn[p] = wantOn[p] || need[o];
  }
  bool closed = false;
  for (uint8_t p = 0; p < GPIO_N; p++) {
    Pin &r = pins[p];
    if (r.driven && (!used[p] || r.low != low)) {  // given up, or the polarity changed
      write(p, false, r.low);
      r.driven = false;
      r.on = false;
    }
    if (!used[p]) continue;
    if (!r.driven) {
      r.low = low;
      gpio_set_level((gpio_num_t)p, false != r.low);  // the open level is set before the pin drives it
      pinMode(p, OUTPUT);
      r.driven = true;
      r.on = false;
    }
    if (wantOn[p]) {
      r.wantedAt = now;
      if (!r.on) {
        write(p, true, r.low);
        r.on = true;
        closed = true;
      }
    } else if (r.on && now - r.wantedAt >= OFF_MS) {
      write(p, false, r.low);
      r.on = false;
    }
  }
  return closed;
}

}  // namespace relays
