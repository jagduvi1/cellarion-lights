// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Who may choose the first password of the device's page.
//
// A device without a password would belong to whoever reaches its page
// first, from the home network or from its open set-up network. So the first
// password can only be chosen by someone with the board in hand: within
// WINDOW_MS of the device starting, the BOOT button must be pressed once;
// the form is then open for OPEN_MS from that press. After the window, with
// no press, the device must be started again (unplugged, or its EN button)
// to try again. A press after the window does nothing here.
//
// Times are milliseconds since the device started, in 64 bits so the window
// never comes round again (32-bit millis() wraps after 49 days).
#pragma once

#include <stdint.h>

namespace lc {

class Claim {
 public:
  static const uint32_t WINDOW_MS = 15UL * 60 * 1000;
  static const uint32_t OPEN_MS = 10UL * 60 * 1000;

  enum State : uint8_t {
    PRESS,   // waiting for the BOOT press
    OPEN,    // pressed: the first password may be chosen
    CLOSED,  // the window passed: start the device again
  };

  // The BOOT button was pressed (a short press).
  void pressed(uint64_t nowMs) {
    if (nowMs < WINDOW_MS) {
      pressedAt_ = nowMs;
      havePress_ = true;
    }
  }

  State state(uint64_t nowMs) const {
    if (havePress_ && nowMs - pressedAt_ < OPEN_MS) return OPEN;
    return nowMs < WINDOW_MS ? PRESS : CLOSED;
  }

  // Seconds until the current state ends by itself (0 when CLOSED).
  uint32_t secondsLeft(uint64_t nowMs) const {
    switch (state(nowMs)) {
      case OPEN: return (uint32_t)((OPEN_MS - (nowMs - pressedAt_) + 999) / 1000);
      case PRESS: return (uint32_t)((WINDOW_MS - nowMs + 999) / 1000);
      default: return 0;
    }
  }

  // The password is chosen: a new press is needed for any later claim.
  void used() { havePress_ = false; }

 private:
  uint64_t pressedAt_ = 0;
  bool havePress_ = false;
};

}  // namespace lc
