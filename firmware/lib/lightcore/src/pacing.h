// SPDX-License-Identifier: AGPL-3.0-or-later
//
// How long the task that draws the strips rests between two rounds.
//
// It runs on the same core as the loop (the page, the stream, the Wi-Fi
// logic) and above it in priority, so while it runs the loop waits. A round
// normally takes well under its period; on long strips a draw can take more
// (an LED takes 30 µs on the wire: 2,048 of them 61 ms, every 33 ms while
// something pulses). Then the task rests as long as the round took, so at
// least half the core is left to the loop whatever the strips are, and the
// loop's watchdog never fires because the lights are busy. It always rests
// at least 1 ms (one tick), so the loop gets its turn after every round.
#pragma once

#include <stdint.h>

namespace lc {

// `tookMs`: how long the round took; `periodMs`: the round's normal period.
inline uint32_t restAfterRoundMs(uint32_t tookMs, uint32_t periodMs) {
  if (tookMs < periodMs) return periodMs - tookMs;  // on time: wake at the next period
  return tookMs > 0 ? tookMs : 1;                   // an overrun: rest as long as it took
}

}  // namespace lc
