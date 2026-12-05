// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Logging to the serial port. Every line ends with a newline: the browser
// installer reads Improv packets from the same port and only finds one that
// starts a line (improv_serial.cpp). Only the loop task logs.
#pragma once

#include <Arduino.h>

#define LOG(fmt, ...) Serial.printf(fmt "\n", ##__VA_ARGS__)
