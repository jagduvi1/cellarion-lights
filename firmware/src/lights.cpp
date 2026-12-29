// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lights.h"

#include <Adafruit_NeoPixel.h>
#include <Arduino.h>
#include <esp_task_wdt.h>
#include <freertos/semphr.h>

#include "color.h"
#include "effects.h"
#include "pacing.h"
#include "relays.h"

namespace lights {

static const uint32_t TEST_MS = 60000;
static const uint32_t REFRESH_MS = 5000;  // redraw a still picture now and then, in case a LED caught noise
static const uint32_t ANIMATE_MS = 33;
static const uint32_t ROUND_MS = 10;      // the render task looks at the time this often

struct Shown {
  lc::Scene scene;
  bool animated[lc::MAX_OUTPUTS];  // an LED of this output pulses or blinks
};

struct StripCfg {
  uint8_t count;
  uint8_t pin[lc::MAX_OUTPUTS];
  uint16_t leds[lc::MAX_OUTPUTS];
  uint16_t type[lc::MAX_OUTPUTS];
  bool rgbw[lc::MAX_OUTPUTS];
  uint8_t relay[lc::MAX_OUTPUTS];  // lc::NO_RELAY = none
  bool relayLow;
  uint8_t maxLevel;
};

struct TestReq {
  uint32_t seq;
  uint8_t mode;
  uint8_t pin;
  uint16_t type;
  bool rgbw;
  uint16_t n;
  uint16_t length;
  uint8_t value;
  uint8_t relay;  // the row's power relay, saved or not
  bool relayLow;
};

// Three pictures: the loop composes into `back`, then swaps it with `ready`
// under the lock; the render task swaps `ready` with `front` under the lock
// and draws `front` without it. Each buffer has one owner at a time, so the
// lock is only ever held for a swap and a few small copies, never while the
// strips are written (show() on a long strip takes tens of milliseconds).
static Shown shownA, shownB, shownC;

// ---- Loop side --------------------------------------------------------------
static lc::Settings cfg;
static lc::OutputSpec specs[lc::MAX_OUTPUTS];
static lc::PowerSpec power;
static const lc::Frame *lastFrame = nullptr;
static uint32_t lastDeadline = 0;
static bool lastOn = false;
static uint32_t testSeq = 0;
static Shown *back = &shownB;
static bool composedOn = false;  // the picture last handed over is a lit frame
static Stats composedStats;      // its figures, for stats()

// ---- Shared, under `lock` ---------------------------------------------------
static SemaphoreHandle_t lock;
static Shown *ready = &shownC;
static bool fresh = false;  // `ready` is newer than `front`
static bool readyOn = false;
static uint32_t readyDeadline = 0;
static lc::EffectTiming timing = lc::DEFAULT_TIMING;
static lc::SignalLook signalNow = {0, 0, 0, 0, 0};
static lc::SignalLook buttonNow = {0, 0, 0, 0, 0};
static bool force = true;
static StripCfg wanted;
static bool rebuild = true;
static TestReq testReq;

// ---- Render task only -------------------------------------------------------
// What the task took from the shared values at the start of a round.
struct Round {
  lc::EffectTiming timing;
  lc::SignalLook signal, button;
  StripCfg want;
  bool rebuild;
  bool force;
  TestReq test;
};

static Shown *front = &shownA;
static bool frameOn = false;
static uint32_t deadline = 0;
static Adafruit_NeoPixel *strips[lc::MAX_OUTPUTS] = {};
static StripCfg built;
static uint32_t shownAt[lc::MAX_OUTPUTS];
static Adafruit_NeoPixel *testStrip = nullptr;
static TestReq testBuilt;
static uint32_t testDone = 0;
static uint32_t testSince = 0;
static bool testOn = false;
static uint32_t testShownAt = 0;

struct Px {
  uint8_t c[4];
};
static Px rgbCol[lc::MAX_LAYERS];
static Px rgbwCol[lc::MAX_LAYERS];

static bool lookLit(const lc::SignalLook &l) { return l.r || l.g || l.b; }

static void setLook(Adafruit_NeoPixel *strip, bool rgbw, const lc::SignalLook &look) {
  if (rgbw) {
    uint8_t c[4];
    lc::toRgbw(look.r, look.g, look.b, c);
    strip->setPixelColor(0, c[0], c[1], c[2], c[3]);
  } else {
    strip->setPixelColor(0, look.r, look.g, look.b);
  }
}

static void rebuildStrips(const StripCfg &want) {
  for (uint8_t o = 0; o < built.count; o++) {
    if (!strips[o]) continue;
    strips[o]->clear();  // nothing stays lit past a shorter strip or on a pin given up
    if (relays::powered(built.relay[o])) strips[o]->show();
    delete strips[o];
    strips[o] = nullptr;
  }
  built = want;
  for (uint8_t o = 0; o < built.count; o++) {
    strips[o] = new Adafruit_NeoPixel(built.leds[o], built.pin[o], built.type[o] + NEO_KHZ800);
    strips[o]->begin();
    shownAt[o] = 0;
  }
}

static void prepareColours(const lc::Scene &s, uint32_t now, const Round &r) {
  for (uint8_t k = 0; k < s.layerCount; k++) {
    if (!s.visible[k]) continue;
    const lc::Layer &l = s.layers[k];
    const float f = (l.level / 100.0f) * (r.want.maxLevel / 100.0f) * s.scale[k] * lc::effectFactor(l.effect, now, r.timing);
    const uint8_t rgb[3] = {l.r, l.g, l.b};
    lc::scaleChannels(rgb, 3, f, rgbCol[k].c);
    uint8_t rgbw[4];
    lc::toRgbw(l.r, l.g, l.b, rgbw);
    lc::scaleChannels(rgbw, 4, f, rgbwCol[k].c);
  }
}

static bool testPowered() { return relays::powered(testBuilt.relay); }

static void draw(uint8_t o, uint32_t now, const Round &r) {
  Adafruit_NeoPixel *strip = strips[o];
  if (!strip) return;
  const lc::Scene &s = front->scene;
  const bool rgbw = built.rgbw[o];
  const bool on = frameOn && o < s.outputCount;
  const uint16_t begin = on ? s.offset[o] : 0;
  const uint16_t length = on ? s.offset[o + 1] - begin : 0;
  const uint16_t n = strip->numPixels();
  for (uint16_t i = 0; i < n; i++) {
    const uint8_t t = i < length ? s.top[begin + i] : 0;
    if (!t) {
      strip->setPixelColor(i, 0);
      continue;
    }
    const uint8_t *c = rgbw ? rgbwCol[t - 1].c : rgbCol[t - 1].c;
    if (rgbw) strip->setPixelColor(i, c[0], c[1], c[2], c[3]);
    else strip->setPixelColor(i, c[0], c[1], c[2]);
  }
  if (o == 0 && n > 0) {
    const lc::SignalLook *look = lookLit(r.button) ? &r.button : (!frameOn && lookLit(r.signal) ? &r.signal : nullptr);
    if (look && lc::signalOn(*look, now)) setLook(strip, rgbw, *look);
  }
  strip->show();
  shownAt[o] = now;
}

static void fillTest(Adafruit_NeoPixel *strip, const TestReq &t) {
  strip->clear();
  const uint8_t v = 64;
  switch (t.mode) {
    case TEST_CHANNELS3:
      strip->setPixelColor(0, v, 0, 0);
      strip->setPixelColor(1, 0, v, 0);
      strip->setPixelColor(2, 0, 0, v);
      break;
    case TEST_CHANNELS4:
      strip->setPixelColor(0, v, 0, 0, 0);
      strip->setPixelColor(1, 0, v, 0, 0);
      strip->setPixelColor(2, 0, 0, v, 0);
      strip->setPixelColor(3, 0, 0, 0, v);
      break;
    case TEST_ORDER:
      strip->setPixelColor(0, v, 0, 0);
      strip->setPixelColor(1, 0, v, 0);
      strip->setPixelColor(2, 0, 0, v);
      if (t.rgbw) strip->setPixelColor(3, 0, 0, 0, v);
      break;
    case TEST_ONE_LED:
      if (t.rgbw) strip->setPixelColor(t.n, 0, 0, 0, v);
      else strip->setPixelColor(t.n, 40, 40, 40);
      break;
    case TEST_ALL:
      for (uint16_t i = 0; i < t.n; i++) {
        if (t.rgbw) strip->setPixelColor(i, 0, 0, 0, t.value);
        else strip->setPixelColor(i, t.value, t.value, t.value);
      }
      break;
  }
}

static bool frontLit[lc::MAX_OUTPUTS];  // output o has a lit LED in `front`

// `need[o]`: output o must have power now. During a test, `test` adds the
// relay of the strip under test (which may not be saved). Waits for a relay
// that just closed.
static bool powerStrips(uint32_t now, const StripCfg &want, const bool *need, const TestReq *test = nullptr) {
  uint8_t relay[lc::MAX_OUTPUTS + 1];
  bool needed[lc::MAX_OUTPUTS + 1];
  uint8_t count = want.count;
  for (uint8_t o = 0; o < count; o++) {
    relay[o] = want.relay[o];
    needed[o] = need[o];
  }
  bool low = want.relayLow;
  if (test) {
    relay[count] = test->relay;
    needed[count++] = true;
    low = test->relayLow;
  }
  const bool closed = relays::update(now, relay, count, low, needed);
  if (closed) vTaskDelay(pdMS_TO_TICKS(relays::SETTLE_MS));
  return closed;
}

static void computeLit() {
  const lc::Scene &s = front->scene;
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    bool lit = false;
    if (o < s.outputCount)
      for (uint16_t i = s.offset[o]; i < s.offset[o + 1] && !lit; i++) lit = s.top[i] != 0;
    frontLit[o] = lit;
  }
}

static void endTest() {
  if (testStrip) {
    testStrip->clear();
    if (testPowered()) testStrip->show();
    delete testStrip;
    testStrip = nullptr;
  }
  testOn = false;
}

// Returns true when the strips need building again (a test ended).
static bool applyTest(uint32_t now, const TestReq &req, const StripCfg &want) {
  testDone = req.seq;
  if (req.mode == TEST_OFF) {
    if (!testOn) return false;
    endTest();
    return true;
  }
  if (!testOn) {
    // Only the test shows: the other strips go dark, so what they drew is
    // not added to the test's current (lights::test() counts them as dark).
    for (uint8_t o = 0; o < built.count; o++) {
      if (!strips[o]) continue;
      strips[o]->clear();
      if (relays::powered(built.relay[o])) strips[o]->show();
    }
  }
  const bool same = testStrip && testBuilt.pin == req.pin && testBuilt.type == req.type &&
                    testBuilt.length == req.length;
  if (!same) {
    if (testStrip) {
      testStrip->clear();
      if (testPowered()) testStrip->show();
      delete testStrip;
    }
    testStrip = new Adafruit_NeoPixel(req.length, req.pin, req.type + NEO_KHZ800);
    testStrip->begin();
  }
  testBuilt = req;
  fillTest(testStrip, testBuilt);
  const bool none[lc::MAX_OUTPUTS] = {};  // the saved strips are dark meanwhile
  powerStrips(now, want, none, &req);
  testStrip->show();
  testOn = true;
  testSince = now;
  testShownAt = now;
  return false;
}

// Asked for (new strips, or the end of a test that took a pin) and not done
// yet: a test keeps the strips as they are until it ends.
static bool needRebuild = false;

static void drawRound(uint32_t now, const Round &r) {
  bool forceNow = r.force;
  if (r.rebuild) needRebuild = true;
  // The frame's time runs during a test too: when it is up, the strips stay
  // dark after the test.
  if (frameOn && (int32_t)(now - deadline) >= 0) {
    frameOn = false;
    forceNow = true;
  }
  if (r.test.seq != testDone && applyTest(now, r.test, r.want)) needRebuild = true;
  const bool looks = lookLit(r.button) || (!frameOn && lookLit(r.signal));
  if (testOn && now - testSince >= TEST_MS) {
    endTest();
    needRebuild = true;  // give the pins back to the strips and draw the frame again
  }
  // Build the strips before the relays are set: building lets go of the old
  // data pins, and one of them may be a relay's pin now.
  if (!testOn && needRebuild) {
    rebuildStrips(r.want);
    needRebuild = false;
    forceNow = true;
  }
  {
    bool need[lc::MAX_OUTPUTS] = {};
    if (!testOn) {
      for (uint8_t o = 0; o < r.want.count; o++) need[o] = (frameOn && frontLit[o]) || (o == 0 && looks);
    }
    if (powerStrips(now, r.want, need, testOn ? &testBuilt : nullptr)) forceNow = true;
  }
  if (testOn) {
    if (now - testShownAt >= REFRESH_MS && testPowered()) {
      testStrip->show();
      testShownAt = now;
    }
    return;
  }
  bool colours = false;
  for (uint8_t o = 0; o < built.count; o++) {
    if (!relays::powered(built.relay[o])) continue;  // no data to a strip without power
    const bool moving = (frameOn && front->animated[o]) || (o == 0 && looks);
    const uint32_t age = now - shownAt[o];
    if (!(forceNow || age >= REFRESH_MS || (moving && age >= ANIMATE_MS))) continue;
    if (frameOn && !colours) {
      prepareColours(front->scene, now, r);
      colours = true;
    }
    draw(o, now, r);
  }
}

static void renderTask(void *) {
  esp_task_wdt_add(nullptr);  // a stuck strip driver restarts the device too
  for (;;) {
    const uint32_t started = millis();
    esp_task_wdt_reset();
    Round r;
    xSemaphoreTake(lock, portMAX_DELAY);
    bool swapped = false;
    if (fresh) {
      swapped = true;
      Shown *was = front;
      front = ready;
      ready = was;
      fresh = false;
      frameOn = readyOn;
      deadline = readyDeadline;
    }
    r.timing = timing;
    r.signal = signalNow;
    r.button = buttonNow;
    r.want = wanted;
    r.rebuild = rebuild;
    r.force = force;
    r.test = testReq;
    rebuild = false;
    force = false;
    xSemaphoreGive(lock);
    if (swapped) computeLit();

    drawRound(started, r);

    // Rest before the next round; at least one tick, and as long as the
    // round took when it overran (pacing.h).
    const uint32_t took = millis() - started;
    vTaskDelay(pdMS_TO_TICKS(lc::restAfterRoundMs(took, ROUND_MS)));
  }
}

// ---- Loop side --------------------------------------------------------------

static void readConfig(const lc::Settings &s, StripCfg &w) {
  cfg = s;
  w.count = s.outputCount;
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    const bool used = o < s.outputCount;
    w.pin[o] = s.outputs[o].pin;
    w.leds[o] = used ? s.outputs[o].leds : 0;
    w.type[o] = lc::neoTypeForOrder(s.outputs[o].order);
    w.rgbw[o] = lc::isRgbwOrder(s.outputs[o].order);
    w.relay[o] = used ? s.outputs[o].relay : lc::NO_RELAY;
    specs[o] = {w.leds[o], w.rgbw[o]};
  }
  w.relayLow = s.relayLow;
  w.maxLevel = s.maxLevel;
  power = {lc::budgetMa(s), s.idleUa, s.channelMa, s.maxLevel};
}

static void markAnimated(Shown &sh) {
  const lc::Scene &s = sh.scene;
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    sh.animated[o] = false;
    if (o >= s.outputCount) continue;
    for (uint16_t i = s.offset[o]; i < s.offset[o + 1] && !sh.animated[o]; i++) {
      const uint8_t t = s.top[i];
      sh.animated[o] = t && s.layers[t - 1].effect != lc::STEADY;
    }
  }
}

// Lay out the current frame (or dark) into `back`; true when lit.
static bool composeBack() {
  const bool live = lastFrame && lastOn && (int32_t)(lastDeadline - millis()) > 0;
  if (live) lc::compose(*lastFrame, specs, cfg.outputCount, power, back->scene);
  else lc::composeDark(specs, cfg.outputCount, power, back->scene);
  markAnimated(*back);
  const lc::Scene &s = back->scene;
  composedOn = live && s.lit > 0;
  composedStats.lit = s.lit;
  composedStats.idleMa = s.idleMa;
  composedStats.wantMa = s.wantMa;
  composedStats.estMa = s.estMa;
  composedStats.lowerScale = s.lowerScale;
  composedStats.upperScale = s.upperScale;
  return composedOn;
}

// Under `lock`: hand the picture in `back` to the render task.
static void handOver(bool on) {
  Shown *was = ready;
  ready = back;
  back = was;
  fresh = true;
  readyOn = on;
  readyDeadline = lastDeadline;
  force = true;
}

void begin(const lc::Settings &s) {
  lock = xSemaphoreCreateMutex();
  readConfig(s, wanted);
  lc::composeDark(specs, cfg.outputCount, power, front->scene);
  markAnimated(*front);
  composeBack();
  xTaskCreateUniversal(renderTask, "lights", 4096, nullptr, 2, nullptr, ARDUINO_RUNNING_CORE);
}

static bool sameStrips(const StripCfg &a, const StripCfg &b) {
  if (a.count != b.count) return false;
  for (uint8_t o = 0; o < a.count; o++)
    if (a.pin[o] != b.pin[o] || a.leds[o] != b.leds[o] || a.type[o] != b.type[o]) return false;
  return true;
}

void configure(const lc::Settings &s) {
  StripCfg w;
  readConfig(s, w);
  const bool on = composeBack();
  xSemaphoreTake(lock, portMAX_DELAY);
  // Building the strips again blanks them for a moment: only when they changed.
  if (!sameStrips(w, wanted)) rebuild = true;
  wanted = w;
  handOver(on);
  xSemaphoreGive(lock);
}

void show(const lc::Frame &frame) {
  lastFrame = &frame;
  lastDeadline = millis() + (uint32_t)frame.ttlS * 1000UL;
  lastOn = frame.ttlS > 0;
  const bool on = composeBack();
  lc::EffectTiming t = lc::DEFAULT_TIMING;
#ifdef LIGHTS_DEV_TUNE
  // Only in a development build: the stand-in server's effects test.
  if (frame.tune.pulseMs) t.pulseMs = frame.tune.pulseMs;
  if (frame.tune.blinkMs) t.blinkMs = frame.tune.blinkMs;
  if (frame.tune.pulseMinPct <= 100) t.pulseMinPct = frame.tune.pulseMinPct;
#endif
  xSemaphoreTake(lock, portMAX_DELAY);
  timing = lc::safeTiming(t);
  handOver(on);
  xSemaphoreGive(lock);
}

static bool sameLook(const lc::SignalLook &a, const lc::SignalLook &b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.onMs == b.onMs && a.periodMs == b.periodMs;
}

void setSignal(lc::Signal s) {
  const lc::SignalLook look = lc::signalLook(s);
  xSemaphoreTake(lock, portMAX_DELAY);
  if (!sameLook(look, signalNow)) {
    signalNow = look;
    force = true;
  }
  xSemaphoreGive(lock);
}

void setButtonLook(const lc::SignalLook &look) {
  xSemaphoreTake(lock, portMAX_DELAY);
  if (!sameLook(look, buttonNow)) {
    buttonNow = look;
    force = true;
  }
  xSemaphoreGive(lock);
}

Stats stats() {
  Stats st = composedStats;
  const int32_t left = (int32_t)(lastDeadline - millis());
  st.on = composedOn && left > 0;
  if (!st.on) {
    st.lit = 0;
    st.wantMa = 0.0f;
    st.estMa = st.idleMa;
    st.lowerScale = 1.0f;
    st.upperScale = 1.0f;
  }
  st.secondsLeft = st.on ? (uint32_t)left / 1000 : 0;
  return st;
}

// The sum of the colour values a small test pattern lights (fillTest).
static uint16_t patternSum(TestMode mode, bool rgbw) {
  switch (mode) {
    case TEST_CHANNELS3: return 3 * 64;
    case TEST_CHANNELS4: return 4 * 64;
    case TEST_ORDER: return (rgbw ? 4 : 3) * 64;
    case TEST_ONE_LED: return rgbw ? 64 : 3 * 40;
    default: return 0;
  }
}

const char *test(TestMode mode, uint8_t pin, const char *order, uint16_t n, uint8_t relay, bool relayLow) {
  TestReq t = {};
  t.mode = mode;
  t.pin = pin;
  t.relay = relay;
  t.relayLow = relayLow;
  if (mode != TEST_OFF) {
    if (!lc::pinUsable(pin)) return "That GPIO cannot drive a strip on this board.";
    // The test strip builds a driver on `pin`, which lets the pin go as an
    // input afterwards: on a relay's pin the relay would stop switching.
    if (relay != lc::NO_RELAY && !lc::pinUsable(relay)) return "That GPIO cannot drive a relay on this board.";
    if (relay == pin) return "The relay and the data wire cannot share a GPIO.";
    for (uint8_t o = 0; o < cfg.outputCount; o++)
      if (cfg.outputs[o].relay == pin) return "That GPIO is a power relay's; choose the strip's data GPIO.";
    uint16_t pattern = 8;  // a few dark LEDs after the pattern make a strip with a white LED show itself
    if (mode == TEST_CHANNELS3) {
      t.type = NEO_RGB;
    } else if (mode == TEST_CHANNELS4) {
      t.type = NEO_RGBW;
      t.rgbw = true;
    } else {
      if (!lc::isOrder(order)) return "Choose a colour order first.";
      t.type = lc::neoTypeForOrder(order);
      t.rgbw = lc::isRgbwOrder(order);
    }
    if (mode == TEST_ONE_LED) {
      if (n >= lc::MAX_LEDS) return "A strip has at most 2,048 LEDs.";
      t.n = n;
      pattern = n + 1;
    }
    if (mode == TEST_ALL) {
      if (n < 1 || n > lc::MAX_LEDS) return "Give the number of LEDs first.";
      t.n = n;
      pattern = n;
    }
    // Clear the rest of a strip already on this pin, so only the test shows.
    t.length = pattern;
    bool saved = false;
    for (uint8_t o = 0; o < cfg.outputCount; o++) {
      if (cfg.outputs[o].pin != pin) continue;
      saved = true;
      if (cfg.outputs[o].leds > t.length) t.length = cfg.outputs[o].leds;
    }
    // Every LED of the saved strips draws while dark during the test (the
    // render task darkens them), and so does the test strip.
    uint32_t dark = saved ? 0 : t.length;
    for (uint8_t o = 0; o < cfg.outputCount; o++) dark += cfg.outputs[o].leds;
    if (mode == TEST_ALL) {
      t.value = lc::testWhiteValue(power, dark, n, t.rgbw, 40);
      if (!t.value) return "The power budget is too small to light all of these LEDs.";
    } else if (lc::roomMa(power, dark) < patternSum(mode, t.rgbw) * lc::stepMa(power)) {
      return "The power budget is too small for this test: the dark LEDs take nearly all of it.";
    }
  }
  xSemaphoreTake(lock, portMAX_DELAY);
  t.seq = ++testSeq;
  testReq = t;
  xSemaphoreGive(lock);
  return nullptr;
}

}  // namespace lights
