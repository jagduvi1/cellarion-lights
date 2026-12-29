// SPDX-License-Identifier: AGPL-3.0-or-later
#include "settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "color.h"

#if defined(__has_include)
#if __has_include(<sdkconfig.h>)
#include <sdkconfig.h>
#endif
#endif

namespace lc {

// ---- Pins ---------------------------------------------------------------

#if defined(CONFIG_IDF_TARGET_ESP32C3)
// 11–17 belong to the flash chip, 18/19 to USB, 20/21 to the serial port,
// 9 is the BOOT button.
static const uint8_t USABLE[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10};
static const uint8_t DISCOURAGED[] = {2, 8};
static const uint8_t DEFAULT_PIN = 4;
static const uint8_t BOOT_PIN = 9;
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
// 19/20 are USB, 26–37 flash and (on some modules) PSRAM, 43/44 the serial
// port, 0 the BOOT button.
static const uint8_t USABLE[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47, 48};
static const uint8_t DISCOURAGED[] = {3};
static const uint8_t DEFAULT_PIN = 16;
static const uint8_t BOOT_PIN = 0;
#else
// The classic ESP32. 6–11 belong to the flash chip, 34–39 can only read,
// 1 and 3 are the serial port, 0 is the BOOT button.
static const uint8_t USABLE[] = {2, 4, 5, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
static const uint8_t DISCOURAGED[] = {2, 12, 15};
static const uint8_t DEFAULT_PIN = 16;
static const uint8_t BOOT_PIN = 0;
#endif

uint8_t defaultPin() { return DEFAULT_PIN; }
uint8_t bootButtonPin() { return BOOT_PIN; }

static bool inList(const uint8_t *list, size_t n, int pin) {
  for (size_t i = 0; i < n; i++)
    if (list[i] == pin) return true;
  return false;
}

bool pinUsable(int pin) { return inList(USABLE, sizeof(USABLE), pin); }
bool pinDiscouraged(int pin) { return inList(DISCOURAGED, sizeof(DISCOURAGED), pin); }

const uint8_t *usablePins(size_t &count) {
  count = sizeof(USABLE);
  return USABLE;
}

// ---- Settings -----------------------------------------------------------

uint16_t budgetMa(const Settings &s) {
  if (s.powerMode != POWER_SUPPLY) return USB_BUDGET_MA;
  return (uint16_t)((uint32_t)s.supplyMa * SUPPLY_SHARE_PCT / 100);
}

static void copyText(char *to, size_t size, const char *from) {
  strncpy(to, from, size - 1);
  to[size - 1] = '\0';
}

void defaultSettings(Settings &s) {
  memset(&s, 0, sizeof(s));
  s.outputCount = 1;
  for (uint8_t o = 0; o < MAX_OUTPUTS; o++) {
    s.outputs[o].pin = o == 0 ? DEFAULT_PIN : 0;
    s.outputs[o].leds = o == 0 ? 300 : 0;
    s.outputs[o].relay = NO_RELAY;
    copyText(s.outputs[o].order, sizeof(s.outputs[o].order), "GRB");
  }
  s.powerMode = POWER_USB;
  s.supplyMa = 2000;
  s.maxLevel = 100;
  s.idleUa = 1000;
  s.channelMa = 20;
}

void sanitize(Settings &s) {
  s.server[sizeof(s.server) - 1] = '\0';
  s.token[sizeof(s.token) - 1] = '\0';
  trimServer(s.server);
  if (s.outputCount < 1) s.outputCount = 1;
  if (s.outputCount > MAX_OUTPUTS) s.outputCount = MAX_OUTPUTS;
  for (uint8_t o = 0; o < MAX_OUTPUTS; o++) {
    OutputCfg &out = s.outputs[o];
    out.order[sizeof(out.order) - 1] = '\0';
    if (!isOrder(out.order)) copyText(out.order, sizeof(out.order), "GRB");
    for (char *c = out.order; *c; c++) *c = (char)toupper(*c);
  }
  // Output 0 is always there; a later output that cannot work is dropped
  // with the ones after it.
  uint32_t total = 0;
  uint8_t kept = 0;
  for (uint8_t o = 0; o < s.outputCount; o++) {
    OutputCfg &out = s.outputs[o];
    if (!pinUsable(out.pin)) {
      if (o > 0) break;
      out.pin = DEFAULT_PIN;
    }
    bool twice = false;
    for (uint8_t p = 0; p < o; p++) twice = twice || s.outputs[p].pin == out.pin;
    if (twice) break;
    if (out.leds < 1) out.leds = 1;
    if (total + out.leds > MAX_LEDS) out.leds = (uint16_t)(MAX_LEDS - total);
    if (out.leds == 0) break;
    total += out.leds;
    kept = o + 1;
  }
  s.outputCount = kept;
  // A relay pin must be usable and not carry the data of a strip that is kept;
  // strips that are not kept have no relay.
  for (uint8_t o = 0; o < MAX_OUTPUTS; o++) {
    OutputCfg &out = s.outputs[o];
    bool bad = o >= kept || (out.relay != NO_RELAY && !pinUsable(out.relay));
    for (uint8_t p = 0; p < kept && !bad; p++) bad = s.outputs[p].pin == out.relay;
    if (bad) out.relay = NO_RELAY;
  }
  if (s.powerMode != POWER_SUPPLY) s.powerMode = POWER_USB;
  if (s.supplyMa < 500) s.supplyMa = 500;
  if (s.supplyMa > 60000) s.supplyMa = 60000;
  if (s.maxLevel < 1) s.maxLevel = 1;
  if (s.maxLevel > 100) s.maxLevel = 100;
  if (s.idleUa < MIN_IDLE_UA) s.idleUa = MIN_IDLE_UA;
  if (s.idleUa > 5000) s.idleUa = 5000;
  if (s.channelMa < MIN_CHANNEL_MA) s.channelMa = MIN_CHANNEL_MA;
  if (s.channelMa > 60) s.channelMa = 60;
}

bool outputsProblem(const OutputCfg *outputs, uint8_t count, char *buf, size_t size) {
  if (count < 1 || count > MAX_OUTPUTS) {
    snprintf(buf, size, "Between 1 and %u strips.", MAX_OUTPUTS);
    return true;
  }
  uint32_t total = 0;
  for (uint8_t o = 0; o < count; o++) {
    const OutputCfg &out = outputs[o];
    if (!pinUsable(out.pin)) {
      snprintf(buf, size, "Strip %u: GPIO %u cannot drive a strip on this board.", o + 1, out.pin);
      return true;
    }
    for (uint8_t p = 0; p < o; p++) {
      if (outputs[p].pin == out.pin) {
        snprintf(buf, size, "Strips %u and %u are both on GPIO %u.", p + 1, o + 1, out.pin);
        return true;
      }
    }
    if (out.relay != NO_RELAY) {
      if (!pinUsable(out.relay)) {
        snprintf(buf, size, "Strip %u: GPIO %u cannot drive a relay on this board.", o + 1, out.relay);
        return true;
      }
      for (uint8_t p = 0; p < count; p++) {
        if (outputs[p].pin == out.relay) {
          snprintf(buf, size, "Strip %u: its relay is on GPIO %u, the data wire of strip %u.", o + 1, out.relay, p + 1);
          return true;
        }
      }
    }
    if (out.leds < 1 || out.leds > MAX_LEDS) {
      snprintf(buf, size, "Strip %u: the number of LEDs must be 1 to %u.", o + 1, MAX_LEDS);
      return true;
    }
    if (!isOrder(out.order)) {
      snprintf(buf, size, "Strip %u: choose a colour order.", o + 1);
      return true;
    }
    total += out.leds;
  }
  if (total > MAX_LEDS) {
    snprintf(buf, size, "At most %u LEDs on all strips together (now %lu).", MAX_LEDS, (unsigned long)total);
    return true;
  }
  return false;
}

// ---- The server ---------------------------------------------------------

void trimServer(char *url) {
  size_t start = 0;
  while (url[start] == ' ' || url[start] == '\t') start++;
  if (start) memmove(url, url + start, strlen(url + start) + 1);
  size_t n = strlen(url);
  while (n > 0 && (url[n - 1] == '/' || url[n - 1] == ' ' || url[n - 1] == '\t')) url[--n] = '\0';
}

static bool startsWithNoCase(const char *s, const char *prefix) {
  for (; *prefix; s++, prefix++)
    if (tolower((unsigned char)*s) != *prefix) return false;
  return true;
}

bool parseServerUrl(const char *url, ServerUrl &out) {
  if (!url) return false;
  memset(&out, 0, sizeof(out));
  const char *p;
  if (startsWithNoCase(url, "https://")) {
    out.https = true;
    p = url + 8;
  } else if (startsWithNoCase(url, "http://")) {
    p = url + 7;
  } else {
    return false;
  }
  size_t h = 0;
  while (*p && *p != ':' && *p != '/') {
    const char c = *p++;
    if (!(isalnum((unsigned char)c) || c == '.' || c == '-')) return false;
    if (h + 1 >= sizeof(out.host)) return false;
    out.host[h++] = (char)tolower((unsigned char)c);
  }
  if (h == 0 || out.host[0] == '.' || out.host[0] == '-') return false;
  out.port = out.https ? 443 : 80;
  if (*p == ':') {
    p++;
    long port = 0;
    int digits = 0;
    while (isdigit((unsigned char)*p)) {
      port = port * 10 + (*p++ - '0');
      if (++digits > 5) return false;
    }
    if (digits == 0 || port < 1 || port > 65535) return false;
    out.port = (uint16_t)port;
  }
  if (*p && *p != '/') return false;
  size_t b = 0;
  for (; *p; p++) {
    const char c = *p;
    if (c <= ' ' || c > '~' || c == '?' || c == '#' || c == '"' || c == '\\') return false;
    if (b + 1 >= sizeof(out.base)) return false;
    out.base[b++] = c;
  }
  while (b > 0 && out.base[b - 1] == '/') out.base[--b] = '\0';
  return true;
}

bool parseIPv4(const char *text, uint32_t &ip) {
  uint32_t value = 0;
  int parts = 0;
  const char *p = text;
  while (parts < 4) {
    if (!isdigit((unsigned char)*p)) return false;
    long part = 0;
    int digits = 0;
    while (isdigit((unsigned char)*p)) {
      part = part * 10 + (*p++ - '0');
      if (++digits > 3) return false;
    }
    if (part > 255) return false;
    value = (value << 8) | (uint32_t)part;
    parts++;
    if (parts < 4) {
      if (*p != '.') return false;
      p++;
    }
  }
  if (*p) return false;
  ip = value;
  return true;
}

bool isPrivateIPv4(uint32_t ip) {
  const uint8_t a = ip >> 24, b = (ip >> 16) & 0xFF;
  return a == 10 || a == 127 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

static bool endsWith(const char *s, const char *suffix) {
  const size_t n = strlen(s), m = strlen(suffix);
  return n >= m && strcmp(s + n - m, suffix) == 0;
}

bool homeSuffix(const char *name) {
  static const char *const LOCAL[] = {".local", ".lan", ".home", ".internal", ".home.arpa", ".localdomain"};
  for (const char *suffix : LOCAL)
    if (endsWith(name, suffix)) return true;
  return false;
}

HostKind hostKind(const char *host) {
  uint32_t ip;
  if (parseIPv4(host, ip)) return isPrivateIPv4(ip) ? HOST_PRIVATE_IP : HOST_PUBLIC_IP;
  if (!strchr(host, '.') || strcmp(host, "localhost") == 0) return HOST_LOCAL_NAME;
  // A name that is all suffix (".lan") was refused by parseServerUrl already.
  return homeSuffix(host) ? HOST_LOCAL_NAME : HOST_NAME;
}

const char *serverProblem(const char *url) {
  if (!url || !*url) return nullptr;  // not set yet
  if (strlen(url) >= 128) return "The server address is too long.";
  ServerUrl u;
  if (!parseServerUrl(url, u)) return "Write the server address as https://name or http://address, like https://cellarion.app.";
  if (!u.https && hostKind(u.host) == HOST_PUBLIC_IP)
    return "Plain http is only for a server on your home network. Use https:// for a server on the internet.";
  return nullptr;
}

bool sameServer(const char *urlA, const char *urlB) {
  ServerUrl a, b;
  if (!parseServerUrl(urlA, a) || !parseServerUrl(urlB, b)) return false;
  return a.https == b.https && strcmp(a.host, b.host) == 0 && a.port == b.port;
}

const char *tokenProblem(const char *token) {
  const size_t n = strlen(token);
  if (n >= 96) return "The token is too long.";
  for (size_t i = 0; i < n; i++)
    if (token[i] <= ' ' || token[i] > '~') return "The token has a character it cannot have (a space?). Paste it again.";
  return nullptr;
}

}  // namespace lc
