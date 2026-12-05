// SPDX-License-Identifier: AGPL-3.0-or-later
#include "textutil.h"

#include <string.h>

namespace lc {

bool htmlEscape(const char *in, char *out, size_t size) {
  size_t at = 0;
  for (; *in; in++) {
    const char *rep = nullptr;
    switch (*in) {
      case '&': rep = "&amp;"; break;
      case '<': rep = "&lt;"; break;
      case '>': rep = "&gt;"; break;
      case '"': rep = "&quot;"; break;
      case '\'': rep = "&#39;"; break;
      default: break;
    }
    const size_t n = rep ? strlen(rep) : 1;
    if (at + n >= size) {
      out[at] = '\0';
      return false;
    }
    if (rep) memcpy(out + at, rep, n);
    else out[at] = *in;
    at += n;
  }
  out[at] = '\0';
  return true;
}

void hexEncode(const uint8_t *bytes, size_t n, char *out) {
  static const char DIGITS[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = DIGITS[bytes[i] >> 4];
    out[2 * i + 1] = DIGITS[bytes[i] & 0x0F];
  }
  out[2 * n] = '\0';
}

void printable(const char *in, size_t n, char *out, size_t size) {
  if (!size) return;
  size_t at = 0;
  for (size_t i = 0; i < n; i++) {
    if (at + 1 >= size) {
      if (size >= 4) memcpy(out + size - 4, "...", 3);
      at = size >= 4 ? size - 1 : at;
      break;
    }
    const unsigned char c = (unsigned char)in[i];
    out[at++] = c >= 0x20 && c < 0x7F ? (char)c : '?';
  }
  out[at] = '\0';
}

bool sameBytes(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

bool sameText(const char *a, const char *b) {
  const size_t n = strlen(a);
  if (n != strlen(b)) return false;
  return sameBytes((const uint8_t *)a, (const uint8_t *)b, n);
}

StreamSearch::StreamSearch(const char *pattern) {
  length_ = strlen(pattern);
  if (length_ >= MAX) length_ = MAX - 1;
  memcpy(pattern_, pattern, length_);
  pattern_[length_] = '\0';
  // fail_[i]: the longest proper prefix of pattern[0..i] that is also its suffix.
  if (length_) fail_[0] = 0;
  size_t k = 0;
  for (size_t i = 1; i < length_; i++) {
    while (k > 0 && pattern_[i] != pattern_[k]) k = fail_[k - 1];
    if (pattern_[i] == pattern_[k]) k++;
    fail_[i] = (uint8_t)k;
  }
}

void StreamSearch::feed(const uint8_t *data, size_t n) {
  if (found_ || length_ == 0) return;
  for (size_t i = 0; i < n; i++) {
    const char c = (char)data[i];
    while (matched_ > 0 && c != pattern_[matched_]) matched_ = fail_[matched_ - 1];
    if (c == pattern_[matched_]) matched_++;
    if (matched_ == length_) {
      found_ = true;
      return;
    }
  }
}

}  // namespace lc
