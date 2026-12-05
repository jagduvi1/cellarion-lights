// SPDX-License-Identifier: AGPL-3.0-or-later
#include "webguard.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#include "settings.h"

namespace lc {

// The longest DNS name. A longer Host is refused, never cut short: a name cut
// at the wrong place could end in an allowed suffix.
static const size_t MAX_HOST = 253;

bool pageHostAllowed(const char *hostHeader, const char *deviceName) {
  if (!hostHeader || !deviceName || !*deviceName) return false;
  char host[MAX_HOST + 1];
  size_t n = 0;
  const char *p = hostHeader;
  for (; *p && *p != ':'; p++) {
    if (n >= MAX_HOST) return false;
    host[n++] = (char)tolower((unsigned char)*p);
  }
  host[n] = '\0';
  if (*p == ':') {  // a port: digits only
    p++;
    if (!*p) return false;
    for (; *p; p++)
      if (!isdigit((unsigned char)*p)) return false;
  }
  if (n == 0) return false;
  uint32_t ip;
  if (parseIPv4(host, ip)) return true;
  const size_t d = strlen(deviceName);
  if (n < d || strncasecmp(host, deviceName, d) != 0) return false;
  const char *rest = host + d;  // "", or the domain behind the name
  return *rest == '\0' || (*rest == '.' && homeSuffix(rest));
}

bool originAllowed(const char *origin, const char *hostHeader) {
  if (!origin || !*origin) return true;
  if (!hostHeader || strncasecmp(origin, "http://", 7) != 0) return false;
  return strcasecmp(origin + 7, hostHeader) == 0;
}

}  // namespace lc
