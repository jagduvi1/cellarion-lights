// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What the parts of the firmware share: the settings, the device's name and
// what happens after a change. main.cpp holds it.
#pragma once

#include <stdint.h>

#include "settings.h"

namespace app {

extern lc::Settings settings;
extern char deviceName[32];  // "cellarion-lights-1a2b": mDNS, DHCP and Improv
extern uint32_t framesShown;

// After the page saved a part of the settings.
void serverChanged();  // server or token: connect again, show set-up signals
void stripsChanged();  // outputs, power, top brightness
void wifiChanged();    // a new network was given: show set-up signals

void restartSoon(uint32_t inMs);

// The BOOT button (button.h): a short press, and the two ways back from a
// forgotten password (see README).
void bootPressed();
void forgetPasswordAndToken();
void factoryReset();

}  // namespace app
