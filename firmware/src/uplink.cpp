// SPDX-License-Identifier: AGPL-3.0-or-later
#include "uplink.h"

#include "tls.h"

namespace uplink {

static char message[120];

Client *open(const lc::ServerUrl &url, WiFiClient &plain, WiFiClientSecure &tls, uint32_t timeoutMs,
             const char *&error) {
  error = nullptr;
  if (url.https) {
    tls.stop();
    prepareTls(tls);
    if (tls.connect(url.host, url.port, (int32_t)timeoutMs)) {
      if (checkCertificateDates(tls) != CERT_DATES_BAD) return &tls;
      tls.stop();
      snprintf(message, sizeof(message), "%s (%s)", CERT_DATES_BAD_TEXT, url.host);
      error = message;
      return nullptr;
    }
    char why[64] = "";
    tls.lastError(why, sizeof(why));
    snprintf(message, sizeof(message), "Could not open https to %s%s%s", url.host, why[0] ? ": " : "", why);
    error = message;
    return nullptr;
  }
  IPAddress ip;
  if (!WiFi.hostByName(url.host, ip)) {
    snprintf(message, sizeof(message), "The name %s was not found", url.host);
    error = message;
    return nullptr;
  }
  const uint32_t a = ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) | ((uint32_t)ip[2] << 8) | ip[3];
  if (!lc::isPrivateIPv4(a)) {
    snprintf(message, sizeof(message), "Plain http only to the home network; %s is on the internet. Use https://",
             url.host);
    error = message;
    return nullptr;
  }
  plain.stop();
  if (plain.connect(ip, url.port, (int32_t)timeoutMs)) {
    plain.setNoDelay(true);
    return &plain;
  }
  snprintf(message, sizeof(message), "No answer from %s port %u", url.host, url.port);
  error = message;
  return nullptr;
}

bool writeHead(Client &client, const char *method, const lc::ServerUrl &url, const char *path, const char *token) {
  const bool defaultPort = url.port == (url.https ? 443 : 80);
  char head[400];
  size_t n = 0;
  // Each piece is added only while it fits whole: a request is never sent cut
  // short (the parts are bounded well below this; the check keeps it so).
  int w = snprintf(head, sizeof(head), "%s %s%s HTTP/1.1\r\nHost: %s", method, url.base, path, url.host);
  if (w < 0 || (size_t)w >= sizeof(head)) return false;
  n = (size_t)w;
  if (!defaultPort) {
    w = snprintf(head + n, sizeof(head) - n, ":%u", url.port);
    if (w < 0 || (size_t)w >= sizeof(head) - n) return false;
    n += (size_t)w;
  }
  w = snprintf(head + n, sizeof(head) - n, "\r\nAuthorization: Bearer %s\r\nUser-Agent: cellarion-lights\r\n", token);
  if (w < 0 || (size_t)w >= sizeof(head) - n) return false;
  client.print(head);
  return true;
}

}  // namespace uplink
