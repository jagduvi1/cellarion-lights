// SPDX-License-Identifier: AGPL-3.0-or-later
#include "report.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "app.h"
#include "color.h"
#include "lights.h"
#include "log.h"
#include "net.h"
#include "status.h"
#include "stream.h"
#include "uplink.h"
#include "version.h"

namespace report {

static uint32_t lastAt = 0;  // 0: never since start
static uint32_t dueAt = 0;   // 0: nothing asked for
static WiFiClient plain;
static WiFiClientSecure tls;

static bool homeServer() {
  lc::ServerUrl u;
  return lc::parseServerUrl(app::settings.server, u) && !u.https;
}

static uint32_t everyMs() { return homeServer() ? 60000UL : 6UL * 3600 * 1000; }
static uint32_t gapOnOpenMs() { return homeServer() ? 0 : 10UL * 60 * 1000; }
static uint32_t gapOnChangeMs() { return homeServer() ? 5000UL : 60000UL; }

static void askAt(uint32_t at) {
  if (!dueAt || (int32_t)(at - dueAt) < 0) dueAt = at ? at : 1;
}

void streamOpened() {
  const uint32_t now = millis();
  if (!lastAt || now - lastAt >= gapOnOpenMs()) askAt(now + 1000);
}

void settingsChanged() {
  const uint32_t now = millis();
  uint32_t at = now + 3000;
  if (lastAt && (int32_t)(lastAt + gapOnChangeMs() - at) > 0) at = lastAt + gapOnChangeMs();
  dueAt = 0;
  askAt(at);
}

void frameShown() {
  if (homeServer()) askAt(millis() + 1500);
}

static void send() {
  const lc::Settings &s = app::settings;
  const bool home = homeServer();
  const lights::Stats st = lights::stats();
  char ip[16];
  snprintf(ip, sizeof(ip), "%s", net::ip().toString().c_str());

  lc::StatusInfo info;
  memset(&info, 0, sizeof(info));
  info.firmware = FIRMWARE_ID;
  info.outputCount = s.outputCount;
  for (uint8_t o = 0; o < s.outputCount; o++) {
    info.leds[o] = s.outputs[o].leds;
    info.rgbw[o] = lc::isRgbwOrder(s.outputs[o].order);
  }
  info.budgetMa = lc::budgetMa(s);
  info.rssi = net::rssi();
  info.uptimeS = millis() / 1000;
  info.heap = ESP.getFreeHeap();
  info.minHeap = ESP.getMinFreeHeap();
  info.lastError = stream::lastProblem();
  info.frames = app::framesShown;
  info.reconnects = stream::reconnects();
  info.lit = st.lit;
  info.estMa = st.estMa;
  info.scale = st.wantMa > 0 ? (st.estMa - st.idleMa) / st.wantMa : 1.0f;
  info.lowerScale = st.lowerScale;
  info.upperScale = st.upperScale;
  info.ip = ip;
  info.pin = s.outputs[0].pin;
  info.order = s.outputs[0].order;
  info.maxLevel = s.maxLevel;

  char body[1024];
  const size_t length = lc::buildStatus(info, home, body, sizeof(body));
  lc::ServerUrl url;
  if (!length || !lc::parseServerUrl(s.server, url)) return;

  const char *why = nullptr;
  Client *c = uplink::open(url, plain, tls, 5000, why);
  if (!c) {
    LOG("[status] not sent: %s", why);
    return;
  }
  if (!uplink::writeHead(*c, "POST", url, "/api/lights/status", s.token)) {
    c->stop();
    return;
  }
  char head[96];
  snprintf(head, sizeof(head), "Content-Type: application/json\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
           (unsigned)length);
  c->print(head);
  c->write((const uint8_t *)body, length);

  // Only the status line matters.
  char statusLine[32];
  size_t n = 0;
  const uint32_t until = millis() + 5000;
  while ((int32_t)(until - millis()) > 0 && n < sizeof(statusLine) - 1) {
    const int ch = c->read();
    if (ch < 0) {
      if (!c->connected()) break;
      delay(5);
      continue;
    }
    if (ch == '\n') break;
    statusLine[n++] = (char)ch;
  }
  statusLine[n] = '\0';
  c->stop();
  const char *space = strchr(statusLine, ' ');
  const int code = space ? atoi(space + 1) : 0;
  if (code != 200) LOG("[status] the server answered %d", code);
}

void loop() {
  if (!stream::up()) return;
  const uint32_t now = millis();
  const bool asked = dueAt && (int32_t)(now - dueAt) >= 0;
  const bool periodic = lastAt && now - lastAt >= everyMs();
  if (!asked && !periodic) return;
  lastAt = now ? now : 1;
  dueAt = 0;
  send();
}

}  // namespace report
