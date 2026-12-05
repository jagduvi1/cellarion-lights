// SPDX-License-Identifier: AGPL-3.0-or-later
//
// When to try the stream again.
//
// The protocol: wait 1 second, then double the wait each time, up to 60.
// Two more rules keep a flapping Wi-Fi from using up the server's limits
// (30 stream requests for each token in 15 minutes, 200 requests for the
// whole household's address):
//   - the wait only starts again from 1 second after a stream that held for a
//     minute; one that drops at once keeps doubling;
//   - a bucket of 10 tries that gains one try a minute, so never more than
//     25 tries in any 15 minutes, whatever the network does.
// Each wait is spread by ±25 % so devices that lost the server together do
// not all come back in the same second.
#pragma once

#include <stdint.h>

namespace lc {

class Backoff {
 public:
  static const uint32_t FIRST_MS = 1000;
  static const uint32_t MAX_MS = 60000;
  static const uint8_t BURST = 10;
  static const uint32_t REFILL_MS = 60000;
  static const uint32_t STABLE_MS = 60000;

  // A try is made now: it takes one from the bucket.
  void tried(uint32_t nowMs) {
    refill(nowMs);
    if (tokens_ > 0) tokens_--;
  }

  // The stream ended after `livedMs` (0 when it never opened). Returns how
  // long to wait before the next try; `random` is any random 32-bit number.
  uint32_t ended(uint32_t nowMs, uint32_t livedMs, uint32_t random) {
    if (livedMs >= STABLE_MS) wait_ = FIRST_MS;
    uint32_t wait = (uint32_t)((uint64_t)wait_ * (750 + random % 501) / 1000);
    wait_ = wait_ * 2 > MAX_MS ? MAX_MS : wait_ * 2;
    return atLeastBucket(nowMs, wait);
  }

  // The server said how long to wait (429 Retry-After, a refused token).
  uint32_t waitAtLeast(uint32_t nowMs, uint32_t waitMs) {
    wait_ = MAX_MS;
    return atLeastBucket(nowMs, waitMs);
  }

  uint8_t tokens(uint32_t nowMs) {
    refill(nowMs);
    return tokens_;
  }

 private:
  void refill(uint32_t nowMs) {
    if (!started_) {
      started_ = true;
      refilledAt_ = nowMs;
      return;
    }
    while (tokens_ < BURST && nowMs - refilledAt_ >= REFILL_MS) {
      tokens_++;
      refilledAt_ += REFILL_MS;
    }
    if (tokens_ >= BURST) refilledAt_ = nowMs;
  }

  uint32_t atLeastBucket(uint32_t nowMs, uint32_t wait) {
    refill(nowMs);
    if (tokens_ > 0) return wait;
    const uint32_t untilToken = REFILL_MS - (nowMs - refilledAt_);
    return wait > untilToken ? wait : untilToken;
  }

  uint32_t wait_ = FIRST_MS;
  uint8_t tokens_ = BURST;
  uint32_t refilledAt_ = 0;
  bool started_ = false;
};

}  // namespace lc
