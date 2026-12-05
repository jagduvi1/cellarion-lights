// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Cellarion lights: an ESP32 that drives LED strips behind the bottles of a
// wine rack and shows what Cellarion tells it.
//
// Cellarion is the brain. It sends the device frames (LED ranges with a
// colour, an effect and a time to live) over one long-lived connection; the
// device knows nothing about racks or bottles. See README.md.
//
// The parts: lights (the strips, in a task of their own), net (Wi-Fi and the
// set-up network), web and page (the device's own page), stream (the
// connection to Cellarion), report (the status report), ota (updates and
// rollback), improv_serial (Wi-Fi from the browser installer), button (the
// way back from a forgotten password). The logic that needs no hardware is in
// lib/lightcore, with its tests in test/.

#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include "app.h"
#include "auth.h"
#include "button.h"
#include "frame.h"
#include "improv_serial.h"
#include "lights.h"
#include "log.h"
#include "net.h"
#include "ota.h"
#include "report.h"
#include "signals.h"
#include "store.h"
#include "stream.h"
#include "version.h"
#include "web.h"

// The loop task may block for up to ~25 s (a TLS connection that times out);
// past a minute it is stuck, and the watchdog restarts the device.
static const uint32_t WATCHDOG_S = 60;

namespace app {

lc::Settings settings;
char deviceName[32];
uint32_t framesShown = 0;

// From power-up, or a change of Wi-Fi, server or token, until the stream
// first opens: only then does the first LED tell what is wrong.
static bool setupPhase = true;
static uint32_t restartAt = 0;

void serverChanged() {
  stream::configure(settings.server, settings.token);
  setupPhase = true;
  report::settingsChanged();
}

void stripsChanged() {
  lights::configure(settings);
  report::settingsChanged();
}

void wifiChanged() { setupPhase = true; }

void restartSoon(uint32_t inMs) {
  restartAt = millis() + inMs;
  if (!restartAt) restartAt = 1;
}

void bootPressed() {
  auth::bootPressed();
  LOG("[button] pressed: signing in is open again%s",
      auth::claimState() == lc::Claim::OPEN ? ", and the page's first password may be chosen" : "");
}

void forgetPasswordAndToken() {
  auth::forget();
  store::clearToken();
  settings.token[0] = '\0';
  restartSoon(500);
}

void factoryReset() {
  store::eraseAll();
  net::forget();
  restartSoon(500);
}

}  // namespace app

// The frame being shown. Large (the protocol's limits), so not on a stack.
static lc::Frame frame;

static void onEvent(const char *event, const char *data, size_t length) {
  if (strcmp(event, "hello") == 0) {
    report::streamOpened();
    return;
  }
  if (strcmp(event, "frame") != 0) return;  // event names this firmware does not know
  if (!lc::parseFrame(data, length, frame)) {
    LOG("[frame] not readable (%u bytes)", (unsigned)length);
    return;
  }
  lights::show(frame);
  app::framesShown++;
  const lights::Stats st = lights::stats();
  LOG("[frame] rev %ld: %u LEDs lit, ttl %u s, about %d mA%s%s", frame.rev, st.lit, frame.ttlS,
      (int)(st.estMa + 0.5f), st.upperScale < 0.999f ? ", all dimmed to fit the budget"
                                                     : st.lowerScale < 0.999f ? ", lower layers dimmed to fit" : "",
      frame.skipped ? ", parts broke the protocol and were left out" : "");
  report::frameShown();
}

void setup() {
  Serial.begin(115200);
  delay(100);
  LOG("");
  LOG("Cellarion lights %s (start: reason %d)", FIRMWARE_VERSION, (int)esp_reset_reason());

  ota::begin();
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(app::deviceName, sizeof(app::deviceName), "cellarion-lights-%02x%02x", mac[4], mac[5]);

  store::load(app::settings);
  const lc::Settings &s = app::settings;
  for (uint8_t o = 0; o < s.outputCount; o++)
    LOG("[setup] strip %u: %u LEDs on GPIO %u, order %s", o + 1, s.outputs[o].leds, s.outputs[o].pin, s.outputs[o].order);
  LOG("[setup] budget %u mA, top brightness %u %%, server %s, token %s", lc::budgetMa(s), s.maxLevel,
      s.server[0] ? s.server : "(none)", s.token[0] ? "saved" : "(none)");

  lights::begin(app::settings);  // dark until a frame arrives
  button::begin();
  auth::begin();
  net::begin(app::deviceName);
  web::begin();
  stream::begin(onEvent);
  stream::configure(app::settings.server, app::settings.token);

  esp_task_wdt_init(WATCHDOG_S, true);
  enableLoopWDT();
}

void loop() {
  improvserial::loop();
  net::loop();
  web::loop();
  stream::loop(net::online());
  report::loop();
  button::loop();

  if (stream::up()) app::setupPhase = false;
  const lc::Settings &s = app::settings;
  const lc::SignalInputs in = {app::setupPhase, net::portalOpen() && !net::online(), net::online(),
                               s.server[0] != '\0' && s.token[0] != '\0', (uint8_t)stream::state()};
  lights::setSignal(lc::setupSignal(in));

  ota::loop(net::pageReachable());

  if (app::restartAt && (int32_t)(millis() - app::restartAt) >= 0) {
    LOG("[setup] starting again");
    delay(50);
    ESP.restart();
  }
}
