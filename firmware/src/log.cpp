// SPDX-License-Identifier: AGPL-3.0-or-later
#include "log.h"

#include <stdarg.h>

namespace logbuf {

static const size_t SIZE = 4096;
static char ring[SIZE];
static size_t head = 0;  // next write
static bool wrapped = false;

void print(const char *fmt, ...) {
  char line[192];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  if ((size_t)n >= sizeof(line)) {
    n = sizeof(line) - 1;
    line[n - 1] = '\n';
  }
  Serial.write((const uint8_t *)line, n);
  for (int i = 0; i < n; i++) {
    ring[head++] = line[i];
    if (head == SIZE) {
      head = 0;
      wrapped = true;
    }
  }
}

String text() {
  String out;
  out.reserve(SIZE + 1);
  if (wrapped) {
    for (size_t i = head; i < SIZE; i++) out += ring[i];
  }
  for (size_t i = 0; i < head; i++) out += ring[i];
  return out;
}

}  // namespace logbuf
