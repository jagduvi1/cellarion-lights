// SPDX-License-Identifier: AGPL-3.0-or-later
// Reading frames and laying them onto the strips.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "color.h"
#include "compose.h"
#include "effects.h"
#include "frame.h"
#include "signals.h"

using namespace lc;

static Frame frame;
static Scene scene;

void setUp() { memset(&frame, 0, sizeof(frame)); }
void tearDown() {}

static bool parse(const char *json) { return parseFrame(json, strlen(json), frame); }

static const PowerSpec PLENTY = {100000, 1000, 20, 100};

static void test_reads_the_example_frame_of_the_protocol() {
  TEST_ASSERT_TRUE(parse(
      "{\"rev\":42,\"ttl\":180,\"layers\":["
      "{\"color\":\"FF8000\",\"effect\":\"steady\",\"level\":25,\"leds\":[[0,57,3],[0,63,3]]},"
      "{\"color\":\"00FF40\",\"effect\":\"pulse\",\"level\":100,\"leds\":[[0,12,3]]}]}"));
  TEST_ASSERT_EQUAL(42, frame.rev);
  TEST_ASSERT_EQUAL(180, frame.ttlS);
  TEST_ASSERT_EQUAL(2, frame.layerCount);
  TEST_ASSERT_EQUAL(3, frame.rangeCount);
  TEST_ASSERT_EQUAL(0, frame.skipped);
  TEST_ASSERT_EQUAL_HEX8(0xFF, frame.layers[0].r);
  TEST_ASSERT_EQUAL_HEX8(0x80, frame.layers[0].g);
  TEST_ASSERT_EQUAL(25, frame.layers[0].level);
  TEST_ASSERT_EQUAL(STEADY, frame.layers[0].effect);
  TEST_ASSERT_EQUAL(PULSE, frame.layers[1].effect);
  TEST_ASSERT_EQUAL(1, frame.ranges[2].layer);
  TEST_ASSERT_EQUAL(12, frame.ranges[2].first);
  TEST_ASSERT_EQUAL(3, frame.ranges[2].count);
}

static void test_a_dark_frame_is_a_frame() {
  TEST_ASSERT_TRUE(parse("{\"rev\":41,\"ttl\":0,\"layers\":[]}"));
  TEST_ASSERT_EQUAL(0, frame.layerCount);
  TEST_ASSERT_EQUAL(0, frame.ttlS);
}

static void test_what_is_not_a_frame_leaves_the_old_one() {
  TEST_ASSERT_TRUE(parse("{\"rev\":7,\"ttl\":60,\"layers\":[{\"color\":\"FFFFFF\",\"leds\":[[0,0,1]]}]}"));
  TEST_ASSERT_FALSE(parse("{\"rev\":8,\"ttl\":60"));
  TEST_ASSERT_FALSE(parse("{\"rev\":8,\"ttl\":60}"));
  TEST_ASSERT_FALSE(parse("{\"rev\":8,\"layers\":{}}"));
  TEST_ASSERT_EQUAL(7, frame.rev);
  TEST_ASSERT_EQUAL(1, frame.layerCount);
}

static void test_unknown_effects_and_fields_are_steady_and_ignored() {
  TEST_ASSERT_TRUE(parse("{\"rev\":1,\"ttl\":10,\"sparkle\":true,\"layers\":["
                         "{\"color\":\"010203\",\"effect\":\"sparkle\",\"glow\":3,\"leds\":[[0,0,1]]},"
                         "{\"color\":\"010203\",\"leds\":[[0,1,1]]},"
                         "{\"color\":\"010203\",\"effect\":\"blink\",\"leds\":[[0,2,1]]}]}"));
  TEST_ASSERT_EQUAL(3, frame.layerCount);
  TEST_ASSERT_EQUAL(STEADY, frame.layers[0].effect);
  TEST_ASSERT_EQUAL(STEADY, frame.layers[1].effect);
  TEST_ASSERT_EQUAL(100, frame.layers[1].level);  // level left out: 100
  TEST_ASSERT_EQUAL(BLINK, frame.layers[2].effect);
}

static void test_layers_and_ranges_that_break_the_protocol_are_left_out() {
  TEST_ASSERT_TRUE(parse("{\"rev\":1,\"ttl\":10,\"layers\":["
                         "{\"color\":\"red\",\"leds\":[[0,0,1]]},"           // not six hex digits
                         "{\"color\":\"00FF00\"},"                            // no leds
                         "{\"color\":\"0000FF\",\"level\":250,\"leds\":["
                         "[0,0,1],[8,0,1],[0,-1,2],[0,0,0],[0,2040,9],[0,1],\"x\",[0,5,2]]}]}"));
  TEST_ASSERT_EQUAL(1, frame.layerCount);
  TEST_ASSERT_EQUAL(100, frame.layers[0].level);  // clamped
  TEST_ASSERT_EQUAL(2, frame.rangeCount);
  TEST_ASSERT_EQUAL(2 + 6, frame.skipped);
  TEST_ASSERT_EQUAL(5, frame.ranges[1].first);
}

static void test_ttl_is_kept_inside_the_limit() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":99999,\"layers\":[]}"));
  TEST_ASSERT_EQUAL(MAX_TTL_S, frame.ttlS);
  TEST_ASSERT_TRUE(parse("{\"ttl\":-5,\"layers\":[]}"));
  TEST_ASSERT_EQUAL(0, frame.ttlS);
  TEST_ASSERT_TRUE(parse("{\"layers\":[]}"));
  TEST_ASSERT_EQUAL(0, frame.ttlS);
}

static void test_more_than_32_layers_keeps_the_first_32() {
  char json[4096] = "{\"ttl\":5,\"layers\":[";
  for (int i = 0; i < 40; i++) {
    char layer[64];
    snprintf(layer, sizeof(layer), "%s{\"color\":\"0A0B0C\",\"leds\":[[0,%d,1]]}", i ? "," : "", i);
    strcat(json, layer);
  }
  strcat(json, "]}");
  TEST_ASSERT_TRUE(parse(json));
  TEST_ASSERT_EQUAL(MAX_LAYERS, frame.layerCount);
  TEST_ASSERT_EQUAL(8, frame.skipped);
}

static void test_the_stand_in_servers_tune_is_read_only_inside_the_safe_limits() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":[],\"tune\":{\"pulseMs\":2000,\"pulseMin\":20,\"blinkMs\":50}}"));
  TEST_ASSERT_EQUAL(2000, frame.tune.pulseMs);
  TEST_ASSERT_EQUAL(20, frame.tune.pulseMinPct);
  TEST_ASSERT_EQUAL(0, frame.tune.blinkMs);  // faster than twice a second: ignored
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":[],\"tune\":{\"pulseMs\":499,\"pulseMin\":5,\"blinkMs\":500}}"));
  TEST_ASSERT_EQUAL(0, frame.tune.pulseMs);
  TEST_ASSERT_EQUAL(255, frame.tune.pulseMinPct);  // too deep: not given
  TEST_ASSERT_EQUAL(500, frame.tune.blinkMs);
}

static void test_a_huge_or_odd_level_is_brought_inside_1_to_100() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":["
                         "{\"color\":\"FFFFFF\",\"level\":1e30,\"leds\":[[0,0,1]]},"
                         "{\"color\":\"FFFFFF\",\"level\":-1e30,\"leds\":[[0,0,1]]},"
                         "{\"color\":\"FFFFFF\",\"level\":49.6,\"leds\":[[0,0,1]]},"
                         "{\"color\":\"FFFFFF\",\"level\":99999999999,\"leds\":[[0,0,1]]}]}"));
  TEST_ASSERT_EQUAL(100, frame.layers[0].level);
  TEST_ASSERT_EQUAL(1, frame.layers[1].level);
  TEST_ASSERT_EQUAL(50, frame.layers[2].level);
  TEST_ASSERT_EQUAL(100, frame.layers[3].level);
}

static void test_no_effect_repeats_more_than_twice_a_second() {
  // Whatever the timing asks for (a strobe of 20 ms, a pulse to black).
  const EffectTiming fast = {20, 0, 20};
  const EffectTiming t = safeTiming(fast);
  TEST_ASSERT_EQUAL(MIN_PERIOD_MS, t.pulseMs);
  TEST_ASSERT_EQUAL(MIN_PERIOD_MS, t.blinkMs);
  TEST_ASSERT_EQUAL(MIN_PULSE_LOW_PCT, t.pulseMinPct);
  // Blink: on for the first 250 ms of each 500, so at most two flashes a second.
  int flashes = 0;
  float was = 0.0f;
  for (uint32_t ms = 0; ms < 1000; ms++) {
    const float f = effectFactor(BLINK, ms, fast);
    if (f > 0.5f && was <= 0.5f) flashes++;
    was = f;
  }
  TEST_ASSERT_EQUAL(2, flashes);
  // Pulse: never below its floor.
  for (uint32_t ms = 0; ms < 2000; ms += 7)
    TEST_ASSERT_TRUE(effectFactor(PULSE, ms, fast) >= MIN_PULSE_LOW_PCT / 100.0f - 0.001f);
  // The set-up and BOOT signals of the first LED keep the same limit.
  for (uint8_t s = SIGNAL_NONE; s <= SIGNAL_REFUSED; s++) {
    const SignalLook look = signalLook((Signal)s);
    if (look.onMs) TEST_ASSERT_TRUE(look.periodMs >= MIN_PERIOD_MS);
  }
  for (uint8_t b = BUTTON_NONE; b <= BUTTON_ERASE; b++) {
    const SignalLook look = buttonLook((ButtonLook)b);
    if (look.onMs) TEST_ASSERT_TRUE(look.periodMs >= MIN_PERIOD_MS);
  }
}

static void test_a_later_layer_wins_where_two_overlap() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":["
                         "{\"color\":\"FF0000\",\"leds\":[[0,0,10]]},"
                         "{\"color\":\"00FF00\",\"leds\":[[0,3,2]]}]}"));
  const OutputSpec out[] = {{10, false}};
  compose(frame, out, 1, PLENTY, scene);
  TEST_ASSERT_EQUAL(1, scene.top[2]);
  TEST_ASSERT_EQUAL(2, scene.top[3]);
  TEST_ASSERT_EQUAL(2, scene.top[4]);
  TEST_ASSERT_EQUAL(1, scene.top[5]);
  TEST_ASSERT_EQUAL(10, scene.lit);
  TEST_ASSERT_EQUAL(8, scene.visible[0]);
  TEST_ASSERT_EQUAL(2, scene.visible[1]);
  TEST_ASSERT_FALSE(scene.animated);
}

static void test_leds_the_device_does_not_have_are_ignored() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":[{\"color\":\"FF0000\",\"effect\":\"pulse\","
                         "\"leds\":[[0,140,10],[0,200,5],[1,0,3],[3,0,3]]}]}"));
  const OutputSpec out[] = {{145, false}, {4, true}};
  compose(frame, out, 2, PLENTY, scene);
  TEST_ASSERT_EQUAL(145, scene.offset[1]);
  TEST_ASSERT_EQUAL(149, scene.offset[2]);
  TEST_ASSERT_EQUAL(5 + 3, scene.lit);
  TEST_ASSERT_EQUAL(1, scene.top[144]);
  TEST_ASSERT_EQUAL(1, scene.top[145]);
  TEST_ASSERT_EQUAL(0, scene.top[148]);
  TEST_ASSERT_TRUE(scene.animated);
}

static void test_outputs_together_never_pass_the_protocols_led_limit() {
  TEST_ASSERT_TRUE(parse("{\"ttl\":5,\"layers\":[{\"color\":\"FF0000\",\"leds\":[[1,0,2048]]}]}"));
  const OutputSpec out[] = {{2000, false}, {2000, false}};
  compose(frame, out, 2, PLENTY, scene);
  TEST_ASSERT_EQUAL(MAX_LEDS, scene.offset[2]);
  TEST_ASSERT_EQUAL(48, scene.lit);
}

static void test_colour_orders_match_the_neopixel_library() {
  TEST_ASSERT_EQUAL_HEX16(0x52, neoTypeForOrder("GRB"));   // NEO_GRB
  TEST_ASSERT_EQUAL_HEX16(0x06, neoTypeForOrder("RGB"));   // NEO_RGB
  TEST_ASSERT_EQUAL_HEX16(0x58, neoTypeForOrder("BRG"));   // NEO_BRG
  TEST_ASSERT_EQUAL_HEX16(0xC6, neoTypeForOrder("RGBW"));  // NEO_RGBW
  TEST_ASSERT_EQUAL_HEX16(0xD2, neoTypeForOrder("GRBW"));  // NEO_GRBW
  TEST_ASSERT_EQUAL_HEX16(0x1B, neoTypeForOrder("WRGB"));  // NEO_WRGB
  TEST_ASSERT_EQUAL_HEX16(0x52, neoTypeForOrder("grb"));
  TEST_ASSERT_FALSE(isOrder("RRG"));
  TEST_ASSERT_FALSE(isOrder("RG"));
  TEST_ASSERT_FALSE(isOrder("RGBX"));
  TEST_ASSERT_FALSE(isOrder("RGBWW"));
  TEST_ASSERT_FALSE(isOrder(""));
  TEST_ASSERT_TRUE(isRgbwOrder("GRBW"));
  TEST_ASSERT_FALSE(isRgbwOrder("GRB"));
}

static void test_white_goes_to_the_white_led() {
  uint8_t c[4];
  toRgbw(255, 128, 64, c);
  TEST_ASSERT_EQUAL(191, c[0]);
  TEST_ASSERT_EQUAL(64, c[1]);
  TEST_ASSERT_EQUAL(0, c[2]);
  TEST_ASSERT_EQUAL(64, c[3]);
}

static void test_pulse_breathes_and_blink_is_on_half_the_time() {
  const EffectTiming t = DEFAULT_TIMING;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.35f, effectFactor(PULSE, 0, t));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, effectFactor(PULSE, 800, t));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, effectFactor(BLINK, 100, t));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, effectFactor(BLINK, 500, t));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, effectFactor(STEADY, 500, t));
}

static void test_a_dimmed_led_keeps_its_strongest_colour_at_the_lowest_step() {
  const uint8_t in[3] = {200, 40, 0};
  uint8_t out[3];
  scaleChannels(in, 3, 0.001f, out);
  TEST_ASSERT_EQUAL(1, out[0]);
  TEST_ASSERT_EQUAL(0, out[1]);
  scaleChannels(in, 3, 0.0f, out);
  TEST_ASSERT_EQUAL(0, out[0]);
  scaleChannels(in, 3, 0.5f, out);
  TEST_ASSERT_EQUAL(100, out[0]);
  TEST_ASSERT_EQUAL(20, out[1]);
}

static void test_a_dimmed_colour_is_rounded_down() {
  // Rounding to the nearest step would let 1 × 0.5 become 1 again, and the
  // strips draw more than the budget counted.
  const uint8_t in[3] = {1, 3, 255};
  uint8_t out[3];
  scaleChannels(in, 3, 0.5f, out);
  TEST_ASSERT_EQUAL(0, out[0]);
  TEST_ASSERT_EQUAL(1, out[1]);
  TEST_ASSERT_EQUAL(127, out[2]);
  scaleChannels(in, 3, 2.0f, out);
  TEST_ASSERT_EQUAL(255, out[2]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_example_frame_of_the_protocol);
  RUN_TEST(test_a_dark_frame_is_a_frame);
  RUN_TEST(test_what_is_not_a_frame_leaves_the_old_one);
  RUN_TEST(test_unknown_effects_and_fields_are_steady_and_ignored);
  RUN_TEST(test_layers_and_ranges_that_break_the_protocol_are_left_out);
  RUN_TEST(test_ttl_is_kept_inside_the_limit);
  RUN_TEST(test_more_than_32_layers_keeps_the_first_32);
  RUN_TEST(test_the_stand_in_servers_tune_is_read_only_inside_the_safe_limits);
  RUN_TEST(test_a_huge_or_odd_level_is_brought_inside_1_to_100);
  RUN_TEST(test_no_effect_repeats_more_than_twice_a_second);
  RUN_TEST(test_a_later_layer_wins_where_two_overlap);
  RUN_TEST(test_leds_the_device_does_not_have_are_ignored);
  RUN_TEST(test_outputs_together_never_pass_the_protocols_led_limit);
  RUN_TEST(test_colour_orders_match_the_neopixel_library);
  RUN_TEST(test_white_goes_to_the_white_led);
  RUN_TEST(test_pulse_breathes_and_blink_is_on_half_the_time);
  RUN_TEST(test_a_dimmed_led_keeps_its_strongest_colour_at_the_lowest_step);
  RUN_TEST(test_a_dimmed_colour_is_rounded_down);
  return UNITY_END();
}
