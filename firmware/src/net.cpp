// SPDX-License-Identifier: AGPL-3.0-or-later
#include "net.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <time.h>

#include "log.h"

namespace net {

static const char *PORTAL_SSID = "cellarion-lights";
static const uint32_t JOIN_MS = 30000;            // joining the saved network at start
static const uint32_t ASKED_JOIN_MS = 20000;      // a network just given: the installer page waits 30 s
static const uint32_t LOST_MS = 30UL * 60 * 1000;  // joined before, gone this long: open the set-up network
static const uint32_t KEEP_PORTAL_MS = 60000;     // after joining from it, so the page can show the address
static const uint32_t KICK_MS = 30000;            // network gone: ask it again this often
static const uint32_t RETRY_MS = 30000;           // set-up network open: try the saved network this often,
static const uint32_t RETRY_BUSY_MS = 120000;     // or this often while a phone is on the set-up network

enum Mode { JOINING, ONLINE, PORTAL };

static Mode mode = JOINING;
static uint32_t since = 0;
static uint32_t lostAt = 0;
static uint32_t kickedAt = 0;
static uint32_t retryAt = 0;
static bool apUp = false;
static uint32_t apCloseAt = 0;
static bool portalJoin = false;  // a network given on the set-up network is being tried
static uint32_t joinLimit = JOIN_MS;
static JoinResult result = JOIN_NONE;
static bool mdnsUp = false;
static bool clockAsked = false;
static char host[32];
static char ssidBuf[33];
static uint8_t portalNet = 4;  // the set-up network is 192.168.<portalNet>.0/24
static DNSServer dns;

const char *savedSsid() {
  wifi_config_t conf;
  ssidBuf[0] = '\0';
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    memcpy(ssidBuf, conf.sta.ssid, 32);
    ssidBuf[32] = '\0';
  }
  return ssidBuf;
}

bool hasSavedNetwork() { return savedSsid()[0] != '\0'; }

static void startAp() {
  if (apUp) return;
  WiFi.softAP(PORTAL_SSID);
  const IPAddress at(192, 168, portalNet, 1);
  WiFi.softAPConfig(at, at, IPAddress(255, 255, 255, 0));
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", WiFi.softAPIP());
  apUp = true;
  LOG("[wifi] set-up network \"%s\" open at %s", PORTAL_SSID, WiFi.softAPIP().toString().c_str());
}

static void stopAp() {
  if (!apUp) return;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apUp = false;
  apCloseAt = 0;
  LOG("[wifi] set-up network closed");
}

// Open the set-up network. With a saved network the station side stays on
// and is tried again on a schedule (loop); the core's own reconnecting is
// switched off meanwhile, because a try every few seconds would keep the
// set-up network faltering.
static void openPortal() {
  const bool saved = hasSavedNetwork();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  WiFi.mode(saved ? WIFI_AP_STA : WIFI_AP);
  startAp();
  mode = PORTAL;
  since = millis();
  retryAt = since + RETRY_MS;
  portalJoin = false;
}

static void tryNetwork(const char *ssid, const char *password) {
  if (ssid) WiFi.begin(ssid, password);
  else WiFi.begin();
  joinLimit = ssid ? ASKED_JOIN_MS : JOIN_MS;
  since = millis();
}

static void goOnline() {
  mode = ONLINE;
  lostAt = 0;
  WiFi.setAutoReconnect(true);
  if (result == JOIN_PENDING) result = JOIN_OK;
  if (apUp) {
    // Joined from the set-up page: keep it a minute so the page can show the
    // new address. Otherwise it closes now.
    if (portalJoin) apCloseAt = millis() + KEEP_PORTAL_MS;
    else stopAp();
  }
  portalJoin = false;
  LOG("[wifi] joined \"%s\", address %s, signal %d dBm", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
      WiFi.RSSI());
  if (!mdnsUp && MDNS.begin(host)) {
    MDNS.addService("http", "tcp", 80);
    mdnsUp = true;
  }
  if (!clockAsked) {
    configTime(0, 0, "pool.ntp.org");  // UTC; for the certificate dates
    clockAsked = true;
  }
}

void begin(const char *hostname) {
  strncpy(host, hostname, sizeof(host) - 1);
  uint8_t mac[6];
  WiFi.macAddress(mac);
  portalNet = 4 + mac[5] % 32;
  WiFi.persistent(true);  // a network given to the device is kept, as Wi-Fi libraries keep it
  WiFi.setHostname(host);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  if (hasSavedNetwork()) {
    LOG("[wifi] joining \"%s\"", savedSsid());
    mode = JOINING;
    tryNetwork(nullptr, nullptr);
  } else {
    LOG("[wifi] no network saved");
    openPortal();
  }
}

void loop() {
  const uint32_t now = millis();
  if (apUp) dns.processNextRequest();
  const bool linked = WiFi.status() == WL_CONNECTED;

  switch (mode) {
    case JOINING:
      if (linked) goOnline();
      else if (now - since > joinLimit) {
        LOG("[wifi] could not join \"%s\"", savedSsid());
        if (result == JOIN_PENDING) result = JOIN_FAILED;
        openPortal();
      }
      break;

    case ONLINE:
      if (linked) {
        lostAt = 0;
      } else {
        if (!lostAt) {
          lostAt = now;
          kickedAt = now;
          LOG("[wifi] the network dropped");
        }
        if (now - lostAt > LOST_MS) {
          LOG("[wifi] the network has been gone for %lu minutes", (unsigned long)(LOST_MS / 60000));
          openPortal();
          break;
        } else if (now - kickedAt > KICK_MS) {
          WiFi.reconnect();
          kickedAt = now;
        }
      }
      if (apCloseAt && (int32_t)(now - apCloseAt) >= 0) stopAp();
      break;

    case PORTAL:
      if (linked) {
        goOnline();
      } else if (portalJoin) {
        if (now - since > joinLimit) {
          LOG("[wifi] could not join the network given");
          result = JOIN_FAILED;
          portalJoin = false;
          WiFi.disconnect();
          retryAt = now + RETRY_MS;
        }
      } else if (hasSavedNetwork() && (int32_t)(now - retryAt) >= 0) {
        // Tried on a schedule whoever is on the set-up network: someone
        // sitting on it must not keep the device off its home network.
        const bool busy = WiFi.softAPgetStationNum() > 0;
        WiFi.begin();
        retryAt = now + (busy ? RETRY_BUSY_MS : RETRY_MS);
      }
      break;
  }
}

bool online() { return mode == ONLINE && WiFi.status() == WL_CONNECTED; }
bool portalOpen() { return apUp; }
bool pageReachable() { return online() || apUp; }
int rssi() { return online() ? WiFi.RSSI() : 0; }
IPAddress ip() { return online() ? WiFi.localIP() : IPAddress(); }
IPAddress portalIp() { return WiFi.softAPIP(); }
JoinResult joinResult() { return result; }

void join(const char *ssid, const char *password) {
  result = JOIN_PENDING;
  LOG("[wifi] joining \"%s\"", ssid);
  if (mode == PORTAL) {
    WiFi.mode(WIFI_AP_STA);  // keep the set-up network up while trying
    portalJoin = true;
  } else {
    WiFi.disconnect();
    mode = JOINING;
  }
  tryNetwork(ssid, password);
}

void forget() {
  WiFi.disconnect(true, true);  // also erases the saved network
}

}  // namespace net
