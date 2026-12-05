// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The dates of a server's certificate.
//
// The TLS library of the core checks that a certificate chains to a root and
// names the host, but not its dates: it is built without a clock. The device
// learns the time from pool.ntp.org once it is on the Wi-Fi (net.cpp), and
// from then on a certificate in the server's chain that has expired, or is
// not valid yet, is refused (tls.cpp). Until the time is known the dates are
// not checked, so a network that blocks NTP never keeps the device from
// Cellarion; a connection opened before the time came is checked as soon as
// it comes (stream.cpp).
#pragma once

#include <stdint.h>

namespace lc {

struct DateTime {
  uint16_t year;
  uint8_t month, day, hour, minute, second;
};

// Seconds since 1970: true when the clock has been set (any time before this
// firmware was written means it was not).
inline bool timeKnown(int64_t epochS) { return epochS >= 1767225600LL; }  // 2026-01-01

// <0, 0, >0 as `a` is before, at or after `b`.
inline int compareDates(const DateTime &a, const DateTime &b) {
  const uint64_t x = (((((uint64_t)a.year * 13 + a.month) * 32 + a.day) * 24 + a.hour) * 60 + a.minute) * 60 + a.second;
  const uint64_t y = (((((uint64_t)b.year * 13 + b.month) * 32 + b.day) * 24 + b.hour) * 60 + b.minute) * 60 + b.second;
  return x < y ? -1 : x > y ? 1 : 0;
}

inline bool withinValidity(const DateTime &from, const DateTime &to, const DateTime &now) {
  return compareDates(from, now) <= 0 && compareDates(now, to) <= 0;
}

}  // namespace lc
