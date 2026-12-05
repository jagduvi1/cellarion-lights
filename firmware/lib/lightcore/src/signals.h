// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What the first LED says during set-up.
//
// Only from power-up (or from a change of Wi-Fi, server or token) until the
// stream first opens. After that the strips show frames and nothing else, and
// a problem is told on the device's page and in Cellarion, never on the rack.
// A frame always wins over a signal.
//
//   amber, steady            joining the Wi-Fi
//   amber, slow blink        no Wi-Fi: the set-up network "cellarion-lights" is open
//   violet, steady           on the Wi-Fi, but no server or token saved yet
//   blue, steady             connecting to the server
//   blue, slow blink         the server was not reached; trying again
//   red, fast blink          the server refused the token
//
// Slow blink: one second on, one off. Fast blink: twice a second (never
// faster: see effects.h).
#pragma once

#include <stdint.h>

namespace lc {

enum Signal : uint8_t {
  SIGNAL_NONE,
  SIGNAL_JOINING,
  SIGNAL_NO_WIFI,
  SIGNAL_NOT_CONFIGURED,
  SIGNAL_CONNECTING,
  SIGNAL_UNREACHED,
  SIGNAL_REFUSED,
};

enum StreamState : uint8_t { STREAM_IDLE, STREAM_CONNECTING, STREAM_UP, STREAM_UNREACHED, STREAM_REFUSED };

struct SignalInputs {
  bool setupPhase;
  bool portalOpen;
  bool wifiConnected;
  bool configured;  // server and token saved
  uint8_t stream;   // StreamState
};

inline Signal setupSignal(const SignalInputs &in) {
  if (!in.setupPhase) return SIGNAL_NONE;
  if (in.portalOpen) return SIGNAL_NO_WIFI;
  if (!in.wifiConnected) return SIGNAL_JOINING;
  if (!in.configured) return SIGNAL_NOT_CONFIGURED;
  switch (in.stream) {
    case STREAM_UP: return SIGNAL_NONE;
    case STREAM_REFUSED: return SIGNAL_REFUSED;
    case STREAM_UNREACHED: return SIGNAL_UNREACHED;
    default: return SIGNAL_CONNECTING;
  }
}

struct SignalLook {
  uint8_t r, g, b;
  uint16_t onMs;      // 0 = steady
  uint16_t periodMs;
};

inline SignalLook signalLook(Signal s) {
  switch (s) {
    case SIGNAL_JOINING: return {40, 16, 0, 0, 0};
    case SIGNAL_NO_WIFI: return {40, 16, 0, 1000, 2000};
    case SIGNAL_NOT_CONFIGURED: return {24, 0, 40, 0, 0};
    case SIGNAL_CONNECTING: return {0, 0, 48, 0, 0};
    case SIGNAL_UNREACHED: return {0, 0, 48, 1000, 2000};
    case SIGNAL_REFUSED: return {56, 0, 0, 250, 500};
    default: return {0, 0, 0, 0, 0};
  }
}

// The BOOT button's countdown on the first LED (button.h), shown over a frame.
enum ButtonLook : uint8_t { BUTTON_NONE, BUTTON_HELD, BUTTON_PASSWORD, BUTTON_ERASE };

inline SignalLook buttonLook(ButtonLook b) {
  switch (b) {
    case BUTTON_HELD: return {24, 24, 24, 0, 0};          // white: keep holding
    case BUTTON_PASSWORD: return {56, 20, 0, 250, 500};   // orange, fast blink
    case BUTTON_ERASE: return {56, 0, 0, 250, 500};       // red, fast blink
    default: return {0, 0, 0, 0, 0};
  }
}

// The most red + green + blue of any look above. The power budget keeps the
// current of one LED at that colour aside for the first LED (compose.h).
const uint16_t MAX_LOOK_SUM = 76;

// Whether a look is lit at `nowMs`.
inline bool signalOn(const SignalLook &look, uint32_t nowMs) {
  if (!look.r && !look.g && !look.b) return false;
  if (!look.onMs || !look.periodMs) return true;
  return nowMs % look.periodMs < look.onMs;
}

}  // namespace lc
