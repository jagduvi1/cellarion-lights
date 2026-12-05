// SPDX-License-Identifier: AGPL-3.0-or-later
#include "button.h"

#include <Arduino.h>

#include "app.h"
#include "lights.h"
#include "log.h"
#include "settings.h"
#include "signals.h"

namespace button {

static const uint32_t SHOW_MS = 1000;
static const uint32_t PASSWORD_MS = 5000;
static const uint32_t ERASE_MS = 15000;

static uint8_t pin;
static bool seenUp = false;  // a pin held low from the start is not a press
static uint32_t downAt = 0;
static uint32_t lastPoll = 0;

void begin() {
  pin = lc::bootButtonPin();
  pinMode(pin, INPUT_PULLUP);
}

static void show(lc::ButtonLook look) { lights::setButtonLook(lc::buttonLook(look)); }

void loop() {
  const uint32_t now = millis();
  if (now - lastPoll < 50) return;
  lastPoll = now;
  const bool down = digitalRead(pin) == LOW;
  if (!down) {
    if (downAt) {
      const uint32_t held = now - downAt;
      downAt = 0;
      show(lc::BUTTON_NONE);
      if (held >= ERASE_MS) {
        LOG("[button] held %lu s: erasing everything", (unsigned long)(held / 1000));
        app::factoryReset();
      } else if (held >= PASSWORD_MS) {
        LOG("[button] held %lu s: clearing the page password and the token", (unsigned long)(held / 1000));
        app::forgetPasswordAndToken();
      } else {
        app::bootPressed();
      }
    }
    seenUp = true;
    return;
  }
  if (!seenUp) return;
  if (!downAt) downAt = now ? now : 1;
  const uint32_t held = now - downAt;
  if (held >= ERASE_MS) show(lc::BUTTON_ERASE);
  else if (held >= PASSWORD_MS) show(lc::BUTTON_PASSWORD);
  else if (held >= SHOW_MS) show(lc::BUTTON_HELD);
}

}  // namespace button
