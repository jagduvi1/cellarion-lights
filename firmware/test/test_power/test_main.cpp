// SPDX-License-Identifier: AGPL-3.0-or-later
// The power budget: what a frame draws, and which layers are dimmed first.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "color.h"
#include "compose.h"
#include "effects.h"
#include "frame.h"
#include "settings.h"
#include "signals.h"

using namespace lc;

static Frame frame;
static Scene scene;

void setUp() { memset(&frame, 0, sizeof(frame)); }
void tearDown() {}

static void parse(const char *json) { TEST_ASSERT_TRUE(parseFrame(json, strlen(json), frame)); }

// The reference rack: 145 LEDs, USB through the board.
static const OutputSpec RACK[] = {{145, false}};
static const PowerSpec USB = {500, 1000, 20, 100};

static void test_a_frame_that_fits_is_not_dimmed() {
  const Fit fit = fitBudget(145, 100, 50, 500);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, fit.lower);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, fit.upper);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 295.0f, fit.estMa);
}

static void test_the_lower_layers_are_dimmed_first() {
  // room 355: the top layer (75) stays whole, the rest shares 280.
  const Fit fit = fitBudget(145, 919, 75, 500);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, fit.upper);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 280.0f / 919.0f, fit.lower);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.0f, fit.estMa);
}

static void test_then_everything_together() {
  // The lower layers at their floor (100) and the top (500) do not fit in
  // 355: both share it in the same proportion.
  const Fit fit = fitBudget(145, 1000, 500, 500);
  const float s = 355.0f / (100.0f + 500.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, s, fit.upper);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, LOWER_FLOOR * s, fit.lower);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.0f, fit.estMa);
}

static void test_only_a_top_layer_is_dimmed_alone() {
  const Fit fit = fitBudget(145, 0, 710, 500);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, fit.upper);
}

static void test_when_dark_leds_take_the_whole_budget_nothing_is_lit() {
  const Fit fit = fitBudget(2048, 10, 10, 500);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, fit.upper);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, fit.lower);
}

static void test_one_led_draws_by_colour_level_and_top_brightness() {
  const Layer white = {255, 255, 255, 100, STEADY};
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 60.0f, layerUnitMa(white, false, USB));
  // On a strip with a white LED, white is one LED, not three.
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 20.0f, layerUnitMa(white, true, USB));
  const Layer dim = {255, 0, 0, 25, PULSE};
  const PowerSpec half = {500, 1000, 20, 50};
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, layerUnitMa(dim, false, half));
}

static void test_a_found_bottle_stays_bright_over_a_rack_view() {
  // A rack view of 49 places (3 LEDs each, two colours at level 25) and one
  // found bottle on top (pulse, level 100).
  parse("{\"ttl\":180,\"layers\":["
        "{\"color\":\"00FF40\",\"effect\":\"steady\",\"level\":25,\"leds\":[[0,0,75]]},"
        "{\"color\":\"FF8000\",\"effect\":\"steady\",\"level\":25,\"leds\":[[0,75,72]]},"
        "{\"color\":\"00FF40\",\"effect\":\"pulse\",\"level\":100,\"leds\":[[0,12,3]]}]}");
  compose(frame, RACK, 1, USB, scene);
  TEST_ASSERT_EQUAL(145, scene.lit);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, scene.scale[2]);
  TEST_ASSERT_TRUE(scene.scale[0] < 1.0f);
  TEST_ASSERT_EQUAL_FLOAT(scene.scale[0], scene.scale[1]);  // the rack view's colours dim alike
  // Up to the budget less what is kept aside (the signal LED, the lowest steps).
  TEST_ASSERT_TRUE(scene.estMa <= 500.0f);
  TEST_ASSERT_TRUE(scene.estMa > 500.0f - signalReserveMa(USB) - 145 * stepMa(USB) - 1.0f);
  TEST_ASSERT_TRUE(scene.animated);
}

static void test_a_rack_view_alone_is_dimmed_evenly() {
  parse("{\"ttl\":300,\"layers\":["
        "{\"color\":\"00FF40\",\"level\":25,\"leds\":[[0,0,75]]},"
        "{\"color\":\"FF8000\",\"level\":25,\"leds\":[[0,75,70]]}]}");
  compose(frame, RACK, 1, USB, scene);
  TEST_ASSERT_TRUE(scene.scale[0] < 1.0f);
  TEST_ASSERT_EQUAL_FLOAT(scene.scale[0], scene.scale[1]);
  TEST_ASSERT_TRUE(scene.estMa <= 500.0f);
}

static void test_layers_at_the_top_layers_level_count_with_it() {
  // A found bottle in front pulses, one behind it blinks: both are the top.
  parse("{\"ttl\":180,\"layers\":["
        "{\"color\":\"FFFFFF\",\"level\":10,\"leds\":[[0,0,145]]},"
        "{\"color\":\"00FF40\",\"effect\":\"blink\",\"level\":100,\"leds\":[[0,20,3]]},"
        "{\"color\":\"00FF40\",\"effect\":\"pulse\",\"level\":100,\"leds\":[[0,12,3]]}]}");
  compose(frame, RACK, 1, USB, scene);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, scene.scale[1]);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, scene.scale[2]);
  TEST_ASSERT_TRUE(scene.scale[0] < 1.0f);
}

static void test_a_hidden_last_layer_is_not_the_top() {
  // The last layer lights only LEDs this device does not have.
  parse("{\"ttl\":60,\"layers\":["
        "{\"color\":\"FFFFFF\",\"level\":20,\"leds\":[[0,0,145]]},"
        "{\"color\":\"FF0000\",\"level\":100,\"leds\":[[5,0,3]]}]}");
  compose(frame, RACK, 1, USB, scene);
  TEST_ASSERT_EQUAL(0, scene.visible[1]);
  TEST_ASSERT_EQUAL_FLOAT(scene.upperScale, scene.scale[0]);
}

static void test_the_dark_leds_are_part_of_the_sum() {
  parse("{\"ttl\":60,\"layers\":[]}");
  compose(frame, RACK, 1, USB, scene);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 145.0f, scene.estMa);
  TEST_ASSERT_EQUAL(0, scene.lit);
}

static void test_strips_with_a_white_led_are_summed_as_such() {
  parse("{\"ttl\":60,\"layers\":[{\"color\":\"FFFFFF\",\"leds\":[[0,0,10],[1,0,10]]}]}");
  const OutputSpec two[] = {{10, false}, {10, true}};
  const PowerSpec big = {100000, 0, 20, 100};
  compose(frame, two, 2, big, scene);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10 * 60.0f + 10 * 20.0f, scene.wantMa);
}

// ---- The worst case, LED by LED -------------------------------------------
//
// What the strips really draw, from the values the render task writes
// (lights.cpp: level × top brightness × the budget's factor × the effect,
// through scaleChannels), plus the brightest signal on the first LED.

static float drawnMa(const Scene &s, const PowerSpec &p, uint32_t nowMs, const EffectTiming &t) {
  float ma = s.idleMa;
  for (uint8_t o = 0; o < s.outputCount; o++) {
    for (uint16_t i = s.offset[o]; i < s.offset[o + 1]; i++) {
      const uint8_t k = s.top[i];
      if (!k) continue;
      const Layer &l = s.layers[k - 1];
      const float f = (l.level / 100.0f) * (p.maxLevel / 100.0f) * s.scale[k - 1] * effectFactor(l.effect, nowMs, t);
      uint32_t sum = 0;
      if (s.rgbw[o]) {
        uint8_t in[4], out[4];
        toRgbw(l.r, l.g, l.b, in);
        scaleChannels(in, 4, f, out);
        sum = (uint32_t)out[0] + out[1] + out[2] + out[3];
      } else {
        const uint8_t in[3] = {l.r, l.g, l.b};
        uint8_t out[3];
        scaleChannels(in, 3, f, out);
        sum = (uint32_t)out[0] + out[1] + out[2];
      }
      ma += sum / 255.0f * p.channelMa;
    }
  }
  return ma + MAX_LOOK_SUM / 255.0f * p.channelMa;  // the first LED may show a signal over it all
}

static uint32_t rnd = 12345;
static uint32_t next() {
  rnd = rnd * 1103515245u + 12345u;
  return rnd >> 8;
}

static void test_what_the_strips_draw_never_passes_the_budget() {
  static const uint16_t BUDGETS[] = {500, 1700, 5100};
  for (int run = 0; run < 400; run++) {
    // Strips, a budget and per-LED figures: some runs barely above the dark
    // LEDs' own draw, where the lowest steps matter most.
    const uint8_t outputs = 1 + next() % 3;
    OutputSpec spec[3];
    uint32_t leds = 0;
    for (uint8_t o = 0; o < outputs; o++) {
      spec[o] = {(uint16_t)(1 + next() % 500), (next() % 4) == 0};
      leds += spec[o].leds;
    }
    PowerSpec p = {BUDGETS[next() % 3], (uint16_t)(MIN_IDLE_UA + next() % 1200), (uint8_t)(MIN_CHANNEL_MA + next() % 56),
                   (uint8_t)(1 + next() % 100)};
    if (run % 4 == 0) p.budgetMa = (uint32_t)(leds * (p.idleUa / 1000.0f)) + next() % 60;
    // A frame of random layers over random ranges.
    memset(&frame, 0, sizeof(frame));
    frame.ttlS = 60;
    frame.layerCount = 1 + next() % 6;
    for (uint8_t k = 0; k < frame.layerCount; k++) {
      frame.layers[k] = {(uint8_t)(next() % 4 == 0 ? next() % 3 : next()), (uint8_t)next(), (uint8_t)next(),
                         (uint8_t)(1 + next() % 100), (uint8_t)(next() % 3)};
      const uint8_t ranges = 1 + next() % 4;
      for (uint8_t r = 0; r < ranges && frame.rangeCount < MAX_RANGES; r++) {
        frame.ranges[frame.rangeCount++] = {k, (uint8_t)(next() % outputs), (uint16_t)(next() % 400),
                                            (uint16_t)(1 + next() % 500)};
      }
    }
    compose(frame, spec, outputs, p, scene);
    // The dark LEDs and the signal alone fill the budget: then nothing at
    // all is lit (there is nothing else to take away).
    const bool full = scene.idleMa + signalReserveMa(p) >= (float)p.budgetMa;
    if (!full) TEST_ASSERT_TRUE(scene.estMa <= (float)p.budgetMa + 0.01f);
    for (uint32_t ms = 0; ms < 1600; ms += 97) {
      const float drawn = drawnMa(scene, p, ms, DEFAULT_TIMING);
      const float limit = full ? scene.idleMa + signalReserveMa(p) : (float)p.budgetMa;
      if (drawn > limit + 0.01f) {
        char why[160];
        snprintf(why, sizeof(why), "run %d: draws %.2f mA of %u (est %.2f, idle %.2f, lit %u)", run, drawn,
                 (unsigned)p.budgetMa, scene.estMa, scene.idleMa, scene.lit);
        TEST_FAIL_MESSAGE(why);
      }
    }
  }
}

static void test_the_reviewers_two_cases() {
  // 480 LEDs through the board: the dark LEDs take 480 of the 500 mA. Lit
  // white, each LED would be held at its lowest step: more than is left, so
  // nothing is lit.
  {
    const OutputSpec out[1] = {{480, false}};
    memset(&frame, 0, sizeof(frame));
    frame.ttlS = 60;
    frame.layerCount = 1;
    frame.layers[0] = {255, 255, 255, 100, STEADY};
    frame.rangeCount = 1;
    frame.ranges[0] = {0, 0, 0, 480};
    compose(frame, out, 1, USB, scene);
    TEST_ASSERT_TRUE(drawnMa(scene, USB, 0, DEFAULT_TIMING) <= 500.0f);
  }
  // Tiny colours that round up would draw twice what was counted.
  {
    const OutputSpec out[1] = {{400, false}};
    memset(&frame, 0, sizeof(frame));
    frame.ttlS = 60;
    frame.layerCount = 2;
    frame.layers[0] = {1, 1, 1, 50, STEADY};
    frame.layers[1] = {255, 255, 255, 100, STEADY};
    frame.rangeCount = 2;
    frame.ranges[0] = {0, 0, 0, 399};
    frame.ranges[1] = {1, 0, 399, 1};
    compose(frame, out, 1, USB, scene);
    TEST_ASSERT_TRUE(drawnMa(scene, USB, 0, DEFAULT_TIMING) <= 500.0f);
  }
}

static void test_the_strip_test_stays_inside_the_budget() {
  // The whole-strip test next to every dark LED of the device.
  for (uint32_t dark = 0; dark <= 600; dark += 50) {
    for (uint16_t n = 1; n <= 2048; n = n * 3 + 1) {
      for (int rgbw = 0; rgbw < 2; rgbw++) {
        const uint8_t v = testWhiteValue(USB, dark + n, n, rgbw, 40);
        if (!v) continue;
        TEST_ASSERT_TRUE(v <= 40);
        const float drawn = (dark + n) * (USB.idleUa / 1000.0f) + n * (rgbw ? 1 : 3) * v / 255.0f * USB.channelMa;
        TEST_ASSERT_TRUE(drawn + signalReserveMa(USB) <= 500.0f + 0.01f);
      }
    }
  }
  // The reference rack through the board: 145 LEDs dim white at 10 of 255
  // (349 mA left beside the dark LEDs and the signal, 34 mA a step).
  TEST_ASSERT_EQUAL(10, testWhiteValue(USB, 145, 145, false, 40));
  TEST_ASSERT_EQUAL(40, testWhiteValue(USB, 145, 10, false, 40));
  TEST_ASSERT_EQUAL(0, testWhiteValue(USB, 600, 600, false, 40));  // the dark LEDs alone are over
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_frame_that_fits_is_not_dimmed);
  RUN_TEST(test_the_lower_layers_are_dimmed_first);
  RUN_TEST(test_then_everything_together);
  RUN_TEST(test_only_a_top_layer_is_dimmed_alone);
  RUN_TEST(test_when_dark_leds_take_the_whole_budget_nothing_is_lit);
  RUN_TEST(test_one_led_draws_by_colour_level_and_top_brightness);
  RUN_TEST(test_a_found_bottle_stays_bright_over_a_rack_view);
  RUN_TEST(test_a_rack_view_alone_is_dimmed_evenly);
  RUN_TEST(test_layers_at_the_top_layers_level_count_with_it);
  RUN_TEST(test_a_hidden_last_layer_is_not_the_top);
  RUN_TEST(test_the_dark_leds_are_part_of_the_sum);
  RUN_TEST(test_strips_with_a_white_led_are_summed_as_such);
  RUN_TEST(test_what_the_strips_draw_never_passes_the_budget);
  RUN_TEST(test_the_reviewers_two_cases);
  RUN_TEST(test_the_strip_test_stays_inside_the_budget);
  return UNITY_END();
}
