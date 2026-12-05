// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Small text helpers for the page and the update check.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace lc {

// Escape &, <, >, " and ' for HTML. Writes at most size - 1 characters and
// always ends `out`; returns false when the text did not fit.
bool htmlEscape(const char *in, char *out, size_t size);

// Lower-case hex of `n` bytes into `out` (2n + 1 bytes).
void hexEncode(const uint8_t *bytes, size_t n, char *out);

// The first `n` bytes of `in` for the serial log: printable ASCII is kept,
// every other byte (line ends, control bytes, UTF-8) becomes '?'. Text that
// came from outside cannot then start a line of its own on the serial port,
// where the browser installer looks for Improv packets. Ends with "..." when
// cut short; always ends `out`.
void printable(const char *in, size_t n, char *out, size_t size);

// Equal, taking the same time wherever the first difference is.
bool sameBytes(const uint8_t *a, const uint8_t *b, size_t n);
bool sameText(const char *a, const char *b);

// Finds a fixed text in a stream of blocks (Knuth–Morris–Pratt), so a match
// that is split between two blocks is still found. Used to check that an
// uploaded file is a firmware of this project before it may be started.
class StreamSearch {
 public:
  explicit StreamSearch(const char *pattern);
  void feed(const uint8_t *data, size_t n);
  bool found() const { return found_; }
  void reset() {
    matched_ = 0;
    found_ = false;
  }

 private:
  static const size_t MAX = 48;
  char pattern_[MAX];
  uint8_t fail_[MAX];
  size_t length_ = 0;
  size_t matched_ = 0;
  bool found_ = false;
};

}  // namespace lc
