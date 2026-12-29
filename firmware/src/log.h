// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Logging to the serial port, and to a ring buffer the device's page serves at
// /log. Every line ends with a newline: the browser installer reads Improv
// packets from the same port and only finds one that starts a line
// (improv_serial.cpp). Only the loop task logs.
#pragma once

#include <Arduino.h>

namespace logbuf {
void print(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// The retained text, oldest first.
String text();
}  // namespace logbuf

#define LOG(fmt, ...) logbuf::print(fmt "\n", ##__VA_ARGS__)
