// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tls.h"

#include <string.h>
#include <time.h>

#include "certdates.h"

extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_cert_x509_crt_bundle_bin_start");

bool isHttps(const char *url) { return url && strncasecmp(url, "https://", 8) == 0; }

void prepareTls(WiFiClientSecure &client) {
  client.setCACertBundle(rootca_crt_bundle_start);
  // Seconds. A handshake on an ESP32 takes one to two; the default would let
  // a dead server hold the device for two minutes.
  client.setHandshakeTimeout(15);
}

static lc::DateTime fromX509(const mbedtls_x509_time &t) {
  return {(uint16_t)t.year, (uint8_t)t.mon, (uint8_t)t.day, (uint8_t)t.hour, (uint8_t)t.min, (uint8_t)t.sec};
}

CertDates checkCertificateDates(WiFiClientSecure &client) {
  const time_t now = time(nullptr);
  if (!lc::timeKnown((int64_t)now)) return CERT_DATES_UNCHECKED;
  const mbedtls_x509_crt *crt = client.getPeerCertificate();
  if (!crt) return CERT_DATES_UNCHECKED;
  struct tm utc;
  gmtime_r(&now, &utc);
  const lc::DateTime today = {(uint16_t)(utc.tm_year + 1900), (uint8_t)(utc.tm_mon + 1), (uint8_t)utc.tm_mday,
                              (uint8_t)utc.tm_hour,           (uint8_t)utc.tm_min,       (uint8_t)utc.tm_sec};
  // The leaf and the intermediates the server sent; the root is ours.
  for (; crt && crt->raw.len; crt = crt->next)
    if (!lc::withinValidity(fromX509(crt->valid_from), fromX509(crt->valid_to), today)) return CERT_DATES_BAD;
  return CERT_DATES_OK;
}
