// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Improv Wi-Fi over serial (https://www.improv-wifi.com/serial/): how a
// browser that has just installed the firmware (ESP Web Tools) gives the
// device the home Wi-Fi and learns its address.
//
// A packet is "IMPROV", version 1, a type, a length, the data and a checksum
// (the sum of all bytes before it, modulo 256). The browser reads log lines
// and packets from the same port, so each packet the device sends starts on a
// line of its own and ends with a newline.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace lc {
namespace improv {

enum Type : uint8_t { TYPE_STATE = 0x01, TYPE_ERROR = 0x02, TYPE_RPC = 0x03, TYPE_RESULT = 0x04 };
enum State : uint8_t { STATE_READY = 0x02, STATE_PROVISIONING = 0x03, STATE_PROVISIONED = 0x04 };
enum Error : uint8_t {
  ERROR_NONE = 0x00,
  ERROR_INVALID_RPC = 0x01,
  ERROR_UNKNOWN_RPC = 0x02,
  ERROR_UNABLE_TO_CONNECT = 0x03,
  ERROR_UNKNOWN = 0xFF,
};
enum Command : uint8_t { CMD_WIFI_SETTINGS = 0x01, CMD_GET_STATE = 0x02, CMD_GET_INFO = 0x03, CMD_GET_NETWORKS = 0x04 };

class Parser {
 public:
  enum Result { NOTHING, COMMAND, BAD_PACKET };

  // Feed one byte from the serial port. COMMAND when a whole, valid RPC
  // packet has arrived: command() and args() describe it until the next feed.
  Result feed(uint8_t byte);

  uint8_t command() const { return buf_[9]; }
  const uint8_t *args() const { return buf_ + 11; }
  uint8_t argsLength() const { return buf_[10]; }

 private:
  uint8_t buf_[9 + 255 + 1];
  uint16_t pos_ = 0;
};

// The SSID and password of a Wi-Fi settings command. False when malformed.
bool parseWifiSettings(const uint8_t *args, uint8_t length, char *ssid, size_t ssidSize, char *password,
                       size_t passwordSize);

// Packets the device sends. Each returns the number of bytes written to
// `out`, 0 when it does not fit. `out` holds 9 + data + 1 bytes.
size_t buildState(uint8_t state, uint8_t *out, size_t size);
size_t buildError(uint8_t error, uint8_t *out, size_t size);
size_t buildResult(uint8_t command, const char *const *strings, uint8_t count, uint8_t *out, size_t size);

}  // namespace improv
}  // namespace lc
