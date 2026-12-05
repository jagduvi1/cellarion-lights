// SPDX-License-Identifier: AGPL-3.0-or-later
#include "improv_serial.h"

#include <Arduino.h>
#include <WiFi.h>

#include "app.h"
#include "improv.h"
#include "net.h"
#include "version.h"

namespace improvserial {

namespace imp = lc::improv;

static imp::Parser parser;
static bool provisioning = false;

#if CONFIG_IDF_TARGET_ESP32C3
static const char *CHIP = "ESP32-C3";
#elif CONFIG_IDF_TARGET_ESP32S3
static const char *CHIP = "ESP32-S3";
#else
static const char *CHIP = "ESP32";
#endif

// A packet on a line of its own, written in one call so nothing is mixed in.
static void send(const uint8_t *packet, size_t n) {
  if (!n) return;
  uint8_t line[300];
  line[0] = '\n';
  memcpy(line + 1, packet, n);
  line[n + 1] = '\n';
  Serial.write(line, n + 2);
}

static void sendState(uint8_t state) {
  uint8_t b[16];
  send(b, imp::buildState(state, b, sizeof(b)));
}

static void sendError(uint8_t error) {
  uint8_t b[16];
  send(b, imp::buildError(error, b, sizeof(b)));
}

static void sendResult(uint8_t command, const char *const *strings, uint8_t count) {
  uint8_t b[280];
  send(b, imp::buildResult(command, strings, count, b, sizeof(b)));
}

static void sendAddress(uint8_t command) {
  char url[32];
  snprintf(url, sizeof(url), "http://%s/", net::ip().toString().c_str());
  const char *strings[] = {url};
  sendResult(command, strings, 1);
}

static uint8_t currentState() {
  if (provisioning) return imp::STATE_PROVISIONING;
  return net::online() ? imp::STATE_PROVISIONED : imp::STATE_READY;
}

static void handle() {
  switch (parser.command()) {
    case imp::CMD_WIFI_SETTINGS: {
      char ssid[33], password[65];
      if (!imp::parseWifiSettings(parser.args(), parser.argsLength(), ssid, sizeof(ssid), password,
                                  sizeof(password))) {
        sendError(imp::ERROR_INVALID_RPC);
        return;
      }
      net::join(ssid, password);
      app::wifiChanged();
      provisioning = true;
      sendState(imp::STATE_PROVISIONING);
      return;
    }
    case imp::CMD_GET_STATE: {
      const uint8_t state = currentState();
      sendState(state);
      if (state == imp::STATE_PROVISIONED) sendAddress(imp::CMD_GET_STATE);
      return;
    }
    case imp::CMD_GET_INFO: {
      const char *strings[] = {FIRMWARE_NAME, FIRMWARE_VERSION, CHIP, app::deviceName};
      sendResult(imp::CMD_GET_INFO, strings, 4);
      return;
    }
    case imp::CMD_GET_NETWORKS: {
      const int n = WiFi.scanNetworks();
      for (int i = 0; i < n; i++) {
        const String ssid = WiFi.SSID(i);
        if (!ssid.length()) continue;
        char rssi[8];
        snprintf(rssi, sizeof(rssi), "%d", WiFi.RSSI(i));
        const char *strings[] = {ssid.c_str(), rssi, WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"};
        sendResult(imp::CMD_GET_NETWORKS, strings, 3);
      }
      WiFi.scanDelete();
      sendResult(imp::CMD_GET_NETWORKS, nullptr, 0);
      return;
    }
    default:
      sendError(imp::ERROR_UNKNOWN_RPC);
  }
}

void loop() {
  for (int budget = 256; budget > 0 && Serial.available() > 0; budget--) {
    switch (parser.feed((uint8_t)Serial.read())) {
      case imp::Parser::COMMAND: handle(); break;
      case imp::Parser::BAD_PACKET: sendError(imp::ERROR_INVALID_RPC); break;
      default: break;
    }
  }
  if (!provisioning) return;
  const net::JoinResult r = net::joinResult();
  if (r == net::JOIN_OK && net::online()) {
    provisioning = false;
    sendState(imp::STATE_PROVISIONED);
    sendAddress(imp::CMD_WIFI_SETTINGS);
  } else if (r == net::JOIN_FAILED) {
    provisioning = false;
    sendError(imp::ERROR_UNABLE_TO_CONNECT);
    sendState(imp::STATE_READY);
  }
}

}  // namespace improvserial
