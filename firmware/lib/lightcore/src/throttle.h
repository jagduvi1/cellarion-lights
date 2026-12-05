// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Wrong passwords on the device's page. Four tries are free; from the fifth
// wrong one, signing in is closed for 30 seconds, doubling with each further
// wrong password up to 15 minutes. A right password opens it again, and so
// does a press of the board's BOOT button (whoever presses it has the board in
// hand). One counter for the whole device: an address on the home network is
// easy to change, so counting per address would not hold anyone back.
//
// The count outlives a restart of the device (auth.cpp keeps it in memory
// that a restart does not clear), so making the device restart never opens
// signing in early.
#pragma once

#include <stdint.h>

namespace lc {

class Throttle {
 public:
  static const uint8_t FREE_TRIES = 4;
  static const uint32_t FIRST_WAIT_MS = 30000;
  static const uint32_t MAX_WAIT_MS = 15UL * 60 * 1000;

  // Seconds until a password may be tried again; 0 when it may now.
  uint32_t waitS(uint32_t nowMs) const {
    if (!closed_) return 0;
    const int32_t left = (int32_t)(until_ - nowMs);
    return left > 0 ? (uint32_t)(left + 999) / 1000 : 0;
  }

  void failed(uint32_t nowMs) {
    if (failures_ < 255) failures_++;
    close(nowMs);
  }

  void succeeded() {
    failures_ = 0;
    closed_ = false;
  }

  // After a restart: `failures` wrong passwords in a row were counted before
  // it. The wait that count earns starts again from now.
  void restore(uint8_t failures, uint32_t nowMs) {
    failures_ = failures;
    closed_ = false;
    close(nowMs);
  }

  uint8_t failures() const { return failures_; }

  // How long `failures` wrong passwords in a row close signing in.
  static uint32_t waitFor(uint8_t failures) {
    if (failures <= FREE_TRIES) return 0;
    uint32_t wait = FIRST_WAIT_MS;
    for (uint8_t i = FREE_TRIES + 1; i < failures && wait < MAX_WAIT_MS; i++) wait *= 2;
    return wait > MAX_WAIT_MS ? MAX_WAIT_MS : wait;
  }

 private:
  void close(uint32_t nowMs) {
    const uint32_t wait = waitFor(failures_);
    if (!wait) return;
    until_ = nowMs + wait;
    closed_ = true;
  }

  uint8_t failures_ = 0;
  bool closed_ = false;
  uint32_t until_ = 0;
};

}  // namespace lc
