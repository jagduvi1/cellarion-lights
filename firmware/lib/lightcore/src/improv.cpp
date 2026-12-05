// SPDX-License-Identifier: AGPL-3.0-or-later
#include "improv.h"

#include <string.h>

namespace lc {
namespace improv {

static const uint8_t HEADER[6] = {'I', 'M', 'P', 'R', 'O', 'V'};
static const uint8_t VERSION = 1;

Parser::Result Parser::feed(uint8_t byte) {
  if (pos_ < 6) {
    if (byte == HEADER[pos_]) {
      buf_[pos_++] = byte;
    } else {
      pos_ = 0;
      if (byte == HEADER[0]) buf_[pos_++] = byte;
    }
    return NOTHING;
  }
  buf_[pos_++] = byte;
  if (pos_ == 7 && byte != VERSION) {
    pos_ = 0;
    return BAD_PACKET;
  }
  if (pos_ < 9) return NOTHING;
  const uint16_t length = buf_[8];
  if (pos_ < 9 + length + 1) return NOTHING;

  // A whole packet: header, version, type, length, data, checksum.
  pos_ = 0;
  uint8_t sum = 0;
  for (uint16_t i = 0; i < 9 + length; i++) sum += buf_[i];
  if (sum != buf_[9 + length]) return BAD_PACKET;
  if (buf_[7] != TYPE_RPC) return NOTHING;
  // RPC data: command, length of its arguments, the arguments.
  if (length < 2 || buf_[10] + 2 != length) return BAD_PACKET;
  return COMMAND;
}

bool parseWifiSettings(const uint8_t *args, uint8_t length, char *ssid, size_t ssidSize, char *password,
                       size_t passwordSize) {
  if (length < 2) return false;
  const uint8_t ssidLength = args[0];
  if (1 + ssidLength + 1 > length || ssidLength == 0 || ssidLength >= ssidSize) return false;
  const uint8_t passwordLength = args[1 + ssidLength];
  if (1 + ssidLength + 1 + passwordLength != length || passwordLength >= passwordSize) return false;
  memcpy(ssid, args + 1, ssidLength);
  ssid[ssidLength] = '\0';
  memcpy(password, args + 2 + ssidLength, passwordLength);
  password[passwordLength] = '\0';
  return true;
}

static size_t finish(uint8_t type, uint8_t dataLength, uint8_t *out) {
  memcpy(out, HEADER, 6);
  out[6] = VERSION;
  out[7] = type;
  out[8] = dataLength;
  uint8_t sum = 0;
  for (size_t i = 0; i < 9u + dataLength; i++) sum += out[i];
  out[9 + dataLength] = sum;
  return 10u + dataLength;
}

size_t buildState(uint8_t state, uint8_t *out, size_t size) {
  if (size < 11) return 0;
  out[9] = state;
  return finish(TYPE_STATE, 1, out);
}

size_t buildError(uint8_t error, uint8_t *out, size_t size) {
  if (size < 11) return 0;
  out[9] = error;
  return finish(TYPE_ERROR, 1, out);
}

size_t buildResult(uint8_t command, const char *const *strings, uint8_t count, uint8_t *out, size_t size) {
  size_t dataLength = 2;
  for (uint8_t i = 0; i < count; i++) {
    const size_t n = strlen(strings[i]);
    if (n > 255) return 0;
    dataLength += 1 + n;
  }
  if (dataLength > 255 || size < 10 + dataLength) return 0;
  uint8_t *data = out + 9;
  data[0] = command;
  data[1] = (uint8_t)(dataLength - 2);
  size_t at = 2;
  for (uint8_t i = 0; i < count; i++) {
    const size_t n = strlen(strings[i]);
    data[at++] = (uint8_t)n;
    memcpy(data + at, strings[i], n);
    at += n;
  }
  return finish(TYPE_RESULT, (uint8_t)dataLength, out);
}

}  // namespace improv
}  // namespace lc
