// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The settings in flash (NVS, namespace "lights").
//
// The keys of the test firmware 0.2 are kept as they were, so a board updated
// from it keeps its server, token and strip: server, token, order, leds, pin,
// budget, maxLevel, idleUa, channelMa. They describe output 0. New keys:
// outputs, pin1…pin7, leds1…leds7, order1…order7, power, supplyMa, and the
// page password (pwSalt, pwHash, pwIter). A key that is not there gets its
// default. Wi-Fi is kept by the ESP32 itself (its own NVS namespace), where
// the test firmware's Wi-Fi library left it too.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "settings.h"

namespace store {

void load(lc::Settings &s);
void saveServer(const lc::Settings &s);
void saveStrips(const lc::Settings &s);
void savePower(const lc::Settings &s);
void clearToken();

struct Password {
  uint8_t salt[16];
  uint8_t hash[32];
  uint32_t iterations;
};
bool loadPassword(Password &p);
void savePassword(const Password &p);
void clearPassword();

// Every setting of this firmware (not Wi-Fi).
void eraseAll();

}  // namespace store
