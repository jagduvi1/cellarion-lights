// SPDX-License-Identifier: AGPL-3.0-or-later
// The talking parts: Improv, the reconnect rules, sign-in throttling, the
// status report, the set-up signals and the text helpers.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "backoff.h"
#include "certdates.h"
#include "claim.h"
#include "improv.h"
#include "pacing.h"
#include "signals.h"
#include "status.h"
#include "textutil.h"
#include "throttle.h"

using namespace lc;

void setUp() {}
void tearDown() {}

// ---- Improv ---------------------------------------------------------------

static size_t rpcPacket(uint8_t command, const uint8_t *args, uint8_t n, uint8_t *out) {
  const uint8_t head[] = {'I', 'M', 'P', 'R', 'O', 'V', 1, improv::TYPE_RPC, (uint8_t)(n + 2), command, n};
  memcpy(out, head, sizeof(head));
  memcpy(out + sizeof(head), args, n);
  uint8_t sum = 0;
  for (size_t i = 0; i < sizeof(head) + n; i++) sum += out[i];
  out[sizeof(head) + n] = sum;
  return sizeof(head) + n + 1;
}

static void test_improv_reads_wifi_settings_among_log_lines() {
  const uint8_t args[] = {4, 'h', 'o', 'm', 'e', 6, 's', 'e', 'c', 'r', 'e', 't'};
  uint8_t packet[64];
  const size_t n = rpcPacket(improv::CMD_WIFI_SETTINGS, args, sizeof(args), packet);
  improv::Parser parser;
  const char *noise = "[wifi] joining\nIMPRO";
  for (const char *c = noise; *c; c++) TEST_ASSERT_EQUAL(improv::Parser::NOTHING, parser.feed((uint8_t)*c));
  improv::Parser::Result last = improv::Parser::NOTHING;
  for (size_t i = 0; i < n; i++) last = parser.feed(packet[i]);
  TEST_ASSERT_EQUAL(improv::Parser::COMMAND, last);
  TEST_ASSERT_EQUAL(improv::CMD_WIFI_SETTINGS, parser.command());
  char ssid[33], password[65];
  TEST_ASSERT_TRUE(improv::parseWifiSettings(parser.args(), parser.argsLength(), ssid, sizeof(ssid), password,
                                             sizeof(password)));
  TEST_ASSERT_EQUAL_STRING("home", ssid);
  TEST_ASSERT_EQUAL_STRING("secret", password);
}

static void test_improv_refuses_a_bad_checksum_and_malformed_settings() {
  uint8_t packet[32];
  const size_t n = rpcPacket(improv::CMD_GET_STATE, nullptr, 0, packet);
  packet[n - 1] ^= 0x55;
  improv::Parser parser;
  improv::Parser::Result last = improv::Parser::NOTHING;
  for (size_t i = 0; i < n; i++) last = parser.feed(packet[i]);
  TEST_ASSERT_EQUAL(improv::Parser::BAD_PACKET, last);

  char ssid[33], password[65];
  const uint8_t tooLong[] = {9, 'a', 'b'};
  TEST_ASSERT_FALSE(improv::parseWifiSettings(tooLong, sizeof(tooLong), ssid, sizeof(ssid), password, sizeof(password)));
  const uint8_t open[] = {3, 'c', 'a', 'b', 0};
  TEST_ASSERT_TRUE(improv::parseWifiSettings(open, sizeof(open), ssid, sizeof(ssid), password, sizeof(password)));
  TEST_ASSERT_EQUAL_STRING("", password);
}

static void test_improv_answers_are_built_to_the_spec() {
  uint8_t out[64];
  TEST_ASSERT_EQUAL(11, improv::buildState(improv::STATE_PROVISIONED, out, sizeof(out)));
  const uint8_t state[] = {'I', 'M', 'P', 'R', 'O', 'V', 1, 1, 1, 4};
  TEST_ASSERT_EQUAL_MEMORY(state, out, sizeof(state));
  uint8_t sum = 0;
  for (int i = 0; i < 10; i++) sum += out[i];
  TEST_ASSERT_EQUAL_HEX8(sum, out[10]);

  const char *strings[] = {"http://10.0.0.5/"};
  const size_t n = improv::buildResult(improv::CMD_WIFI_SETTINGS, strings, 1, out, sizeof(out));
  const size_t url = strlen(strings[0]);
  TEST_ASSERT_EQUAL(9 + 2 + 1 + url + 1, n);
  TEST_ASSERT_EQUAL(improv::TYPE_RESULT, out[7]);
  TEST_ASSERT_EQUAL(2 + 1 + url, out[8]);
  TEST_ASSERT_EQUAL(improv::CMD_WIFI_SETTINGS, out[9]);
  TEST_ASSERT_EQUAL(1 + url, out[10]);
  TEST_ASSERT_EQUAL(url, out[11]);
  TEST_ASSERT_EQUAL_MEMORY(strings[0], out + 12, url);
  TEST_ASSERT_EQUAL(0, improv::buildResult(1, strings, 1, out, 20));  // does not fit

  // An empty list ends a list of networks.
  TEST_ASSERT_EQUAL(12, improv::buildResult(improv::CMD_GET_NETWORKS, nullptr, 0, out, sizeof(out)));
}

// ---- Reconnecting ---------------------------------------------------------

static void test_the_wait_doubles_up_to_a_minute_with_jitter() {
  Backoff b;
  uint32_t now = 0;
  const uint32_t expected[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
  for (uint32_t want : expected) {
    b.tried(now);
    const uint32_t lowest = b.ended(now, 0, 0);
    TEST_ASSERT_EQUAL(want * 3 / 4, lowest);
    now += 61000;  // keeps the bucket full
  }
  Backoff c;
  c.tried(0);
  const uint32_t highest = c.ended(0, 0, 500);
  TEST_ASSERT_EQUAL(1250, highest);
}

static void test_the_wait_starts_again_only_after_a_stream_that_held() {
  Backoff b;
  for (int i = 0; i < 5; i++) b.ended(0, 5000, 0);  // drops after 5 s keep doubling
  TEST_ASSERT_EQUAL(32000 * 3 / 4, b.ended(0, 5000, 0));
  TEST_ASSERT_EQUAL(1000 * 3 / 4, b.ended(0, 120000, 0));
}

static void test_a_flapping_network_never_passes_25_tries_in_15_minutes() {
  // A stream that opens and drops at once, for three hours.
  Backoff b;
  static uint32_t tries[2000];
  size_t count = 0;
  uint32_t now = 1;
  b.ended(now, 120000, 0);  // start from the shortest wait
  while (now < 3UL * 3600 * 1000 && count < 2000) {
    b.tried(now);
    tries[count++] = now;
    now += b.ended(now, 120000, 0) + 1;  // "held", so the wait never grows: only the bucket limits
  }
  size_t worst = 0;
  for (size_t i = 0; i < count; i++) {
    size_t inWindow = 0;
    for (size_t j = i; j < count && tries[j] - tries[i] < 15UL * 60 * 1000; j++) inWindow++;
    if (inWindow > worst) worst = inWindow;
  }
  TEST_ASSERT_LESS_OR_EQUAL(25, worst);
  TEST_ASSERT_GREATER_OR_EQUAL(10, worst);
}

static void test_the_servers_retry_after_is_kept() {
  Backoff b;
  TEST_ASSERT_EQUAL(60000, b.waitAtLeast(0, 60000));
}

// ---- Sign-in throttling ---------------------------------------------------

static void test_wrong_passwords_close_sign_in_for_longer_and_longer() {
  Throttle t;
  for (int i = 0; i < 4; i++) t.failed(1000);
  TEST_ASSERT_EQUAL(0, t.waitS(1000));
  t.failed(1000);
  TEST_ASSERT_EQUAL(30, t.waitS(1000));
  TEST_ASSERT_EQUAL(0, t.waitS(31000));
  t.failed(31000);
  TEST_ASSERT_EQUAL(60, t.waitS(31000));
  for (int i = 0; i < 20; i++) t.failed(31000);
  TEST_ASSERT_EQUAL(15 * 60, t.waitS(31000));
  t.succeeded();
  TEST_ASSERT_EQUAL(0, t.waitS(31000));
  TEST_ASSERT_EQUAL(0, t.failures());
}

static void test_a_restart_never_opens_signing_in_early() {
  Throttle before;
  for (int i = 0; i < 8; i++) before.failed(5000);  // 4 minutes
  const uint32_t wait = before.waitS(5000);
  TEST_ASSERT_GREATER_THAN(0, wait);
  // The count is kept across the restart; the clock starts at 0 again.
  Throttle after;
  after.restore(before.failures(), 0);
  TEST_ASSERT_EQUAL(wait, after.waitS(0));
  TEST_ASSERT_EQUAL(before.failures(), after.failures());
  // A further wrong password doubles on from there.
  after.failed(0);
  TEST_ASSERT_EQUAL(wait * 2, after.waitS(0));
  // A count within the free tries closes nothing.
  Throttle few;
  few.restore(3, 0);
  TEST_ASSERT_EQUAL(0, few.waitS(0));
  // A BOOT press (succeeded) opens it at once.
  after.succeeded();
  TEST_ASSERT_EQUAL(0, after.waitS(0));
}

// ---- The first password ---------------------------------------------------

static void test_the_first_password_needs_a_boot_press_within_the_window() {
  Claim c;
  TEST_ASSERT_EQUAL(Claim::PRESS, c.state(0));
  TEST_ASSERT_EQUAL(Claim::PRESS, c.state(Claim::WINDOW_MS - 1));
  TEST_ASSERT_EQUAL(Claim::CLOSED, c.state(Claim::WINDOW_MS));
  // Pressed at minute 5: open for 10 minutes from the press.
  c.pressed(5UL * 60 * 1000);
  TEST_ASSERT_EQUAL(Claim::OPEN, c.state(5UL * 60 * 1000));
  TEST_ASSERT_EQUAL(Claim::OPEN, c.state(15UL * 60 * 1000 - 1));
  TEST_ASSERT_EQUAL(600, c.secondsLeft(5UL * 60 * 1000));
  TEST_ASSERT_EQUAL(Claim::CLOSED, c.state(15UL * 60 * 1000));
  // Pressed late in the window: still the full 10 minutes.
  Claim late;
  late.pressed(Claim::WINDOW_MS - 1000);
  TEST_ASSERT_EQUAL(Claim::OPEN, late.state(Claim::WINDOW_MS + 5UL * 60 * 1000));
  // A press after the window does nothing.
  Claim after;
  after.pressed(Claim::WINDOW_MS);
  TEST_ASSERT_EQUAL(Claim::CLOSED, after.state(Claim::WINDOW_MS));
  // The window never comes round again (a 32-bit millisecond clock would after 49 days).
  TEST_ASSERT_EQUAL(Claim::CLOSED, after.state(4294967296ULL + 1000));
  // Once used, a new press is needed.
  late.used();
  TEST_ASSERT_EQUAL(Claim::PRESS, late.state(Claim::WINDOW_MS - 500));
}

// ---- The drawing task's pace ----------------------------------------------

static void test_the_drawing_task_always_leaves_the_loop_its_turn() {
  // On time: wake at the next period, and always rest at least 1 ms.
  TEST_ASSERT_EQUAL(10, restAfterRoundMs(0, 10));
  TEST_ASSERT_EQUAL(1, restAfterRoundMs(9, 10));
  // An overrun (2,048 LEDs take 61 ms on the wire): rest as long as it took.
  TEST_ASSERT_EQUAL(10, restAfterRoundMs(10, 10));
  TEST_ASSERT_EQUAL(61, restAfterRoundMs(61, 10));
  TEST_ASSERT_EQUAL(1, restAfterRoundMs(0, 0));
  // Over any run of rounds, the task takes at most half the time it is busy
  // past its period, and never all of it.
  for (uint32_t took = 0; took <= 500; took++) {
    const uint32_t rest = restAfterRoundMs(took, 10);
    TEST_ASSERT_GREATER_OR_EQUAL(1, rest);
    if (took >= 10) TEST_ASSERT_GREATER_OR_EQUAL(took, rest);
  }
}

// ---- Certificate dates ----------------------------------------------------

static void test_a_certificate_is_checked_against_its_dates_once_the_time_is_known() {
  TEST_ASSERT_FALSE(timeKnown(0));          // the clock was never set
  TEST_ASSERT_FALSE(timeKnown(86400 * 30));  // January 1970
  TEST_ASSERT_TRUE(timeKnown(1795000000));   // 2026
  const DateTime from = {2026, 9, 1, 0, 0, 0}, to = {2026, 11, 30, 23, 59, 59};
  TEST_ASSERT_TRUE(withinValidity(from, to, {2026, 10, 15, 12, 0, 0}));
  TEST_ASSERT_TRUE(withinValidity(from, to, from));
  TEST_ASSERT_TRUE(withinValidity(from, to, to));
  TEST_ASSERT_FALSE(withinValidity(from, to, {2026, 12, 1, 0, 0, 0}));     // expired
  TEST_ASSERT_FALSE(withinValidity(from, to, {2026, 8, 31, 23, 59, 59}));  // not valid yet
  TEST_ASSERT_FALSE(withinValidity(from, to, {2027, 1, 1, 0, 0, 0}));
}

// ---- The status report ----------------------------------------------------

static StatusInfo sampleStatus() {
  StatusInfo s;
  memset(&s, 0, sizeof(s));
  s.firmware = "cellarion-lights 1.0.0";
  s.outputCount = 2;
  s.leds[0] = 145;
  s.leds[1] = 60;
  s.rgbw[1] = true;
  s.budgetMa = 500;
  s.rssi = -71;
  s.uptimeS = 5400;
  s.heap = 180000;
  s.lastError = "";
  s.scale = 1.0f;
  s.lowerScale = 1.0f;
  s.upperScale = 1.0f;
  s.ip = "10.0.0.5";
  s.order = "GRB";
  s.pin = 16;
  s.maxLevel = 100;
  return s;
}

static void test_the_status_report_carries_the_protocol_fields() {
  char body[1024];
  const StatusInfo s = sampleStatus();
  TEST_ASSERT_GREATER_THAN(0, buildStatus(s, false, body, sizeof(body)));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"protocol\":1"));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"firmware\":\"cellarion-lights 1.0.0\""));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"outputs\":[{\"leds\":145,\"kind\":\"rgb\"},{\"leds\":60,\"kind\":\"rgbw\"}]"));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"budgetMa\":500"));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"rssi\":-71"));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"heap\":180000"));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"lastError\":\"\""));
}

static void test_the_address_goes_only_to_a_home_server() {
  char body[1024];
  const StatusInfo s = sampleStatus();
  buildStatus(s, false, body, sizeof(body));
  TEST_ASSERT_NULL(strstr(body, "10.0.0.5"));
  TEST_ASSERT_NULL(strstr(body, "\"pin\""));
  buildStatus(s, true, body, sizeof(body));
  TEST_ASSERT_NOT_NULL(strstr(body, "\"ip\":\"10.0.0.5\""));
}

static void test_the_status_report_stays_small() {
  char body[4096];
  StatusInfo s = sampleStatus();
  s.outputCount = 8;
  char longError[101];
  memset(longError, 'x', 100);
  longError[100] = '\0';
  s.lastError = longError;
  const size_t n = buildStatus(s, true, body, sizeof(body));
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_LESS_THAN(1024, n);
  TEST_ASSERT_EQUAL(0, buildStatus(s, true, body, 64));
}

// ---- Set-up signals -------------------------------------------------------

static void test_the_first_led_tells_what_set_up_waits_for() {
  SignalInputs in = {true, false, false, false, STREAM_IDLE};
  TEST_ASSERT_EQUAL(SIGNAL_JOINING, setupSignal(in));
  in.portalOpen = true;
  TEST_ASSERT_EQUAL(SIGNAL_NO_WIFI, setupSignal(in));
  in.portalOpen = false;
  in.wifiConnected = true;
  TEST_ASSERT_EQUAL(SIGNAL_NOT_CONFIGURED, setupSignal(in));
  in.configured = true;
  TEST_ASSERT_EQUAL(SIGNAL_CONNECTING, setupSignal(in));
  in.stream = STREAM_UNREACHED;
  TEST_ASSERT_EQUAL(SIGNAL_UNREACHED, setupSignal(in));
  in.stream = STREAM_REFUSED;
  TEST_ASSERT_EQUAL(SIGNAL_REFUSED, setupSignal(in));
  in.stream = STREAM_UP;
  TEST_ASSERT_EQUAL(SIGNAL_NONE, setupSignal(in));
  in.stream = STREAM_REFUSED;
  in.setupPhase = false;  // in normal use the strip shows frames only
  TEST_ASSERT_EQUAL(SIGNAL_NONE, setupSignal(in));
}

static void test_signal_looks_differ_by_colour_or_blink() {
  const Signal all[] = {SIGNAL_JOINING, SIGNAL_NO_WIFI, SIGNAL_NOT_CONFIGURED, SIGNAL_CONNECTING, SIGNAL_UNREACHED,
                        SIGNAL_REFUSED};
  for (size_t i = 0; i < 6; i++) {
    const SignalLook a = signalLook(all[i]);
    TEST_ASSERT_TRUE(a.r || a.g || a.b);
    for (size_t j = i + 1; j < 6; j++) {
      const SignalLook b = signalLook(all[j]);
      const bool same = a.r == b.r && a.g == b.g && a.b == b.b && a.onMs == b.onMs && a.periodMs == b.periodMs;
      TEST_ASSERT_FALSE(same);
    }
  }
  const SignalLook slow = signalLook(SIGNAL_NO_WIFI);
  TEST_ASSERT_TRUE(signalOn(slow, 500));
  TEST_ASSERT_FALSE(signalOn(slow, 1500));
  TEST_ASSERT_FALSE(signalOn(signalLook(SIGNAL_NONE), 0));
}

static void test_the_power_reserve_covers_every_look_of_the_first_led() {
  for (uint8_t s = SIGNAL_NONE; s <= SIGNAL_REFUSED; s++) {
    const SignalLook l = signalLook((Signal)s);
    TEST_ASSERT_TRUE(l.r + l.g + l.b <= MAX_LOOK_SUM);
  }
  uint16_t most = 0;
  for (uint8_t b = BUTTON_NONE; b <= BUTTON_ERASE; b++) {
    const SignalLook l = buttonLook((ButtonLook)b);
    TEST_ASSERT_TRUE(l.r + l.g + l.b <= MAX_LOOK_SUM);
    if (l.r + l.g + l.b > most) most = l.r + l.g + l.b;
  }
  TEST_ASSERT_EQUAL(MAX_LOOK_SUM, most);  // no more kept aside than needed
}

static void test_text_from_the_server_never_starts_a_line_on_the_serial_port() {
  char out[32];
  // A server's hello with a line end and a made-up Improv packet behind it.
  const char hello[] = "{\"protocol\":1}\nIMPROV\x01\x04\x02\x01\x00";
  printable(hello, sizeof(hello) - 1, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"protocol\":1}?IMPROV?????", out);
  TEST_ASSERT_NULL(strchr(out, '\n'));
  printable("abcdefghijklmnopqrstuvwxyz0123456789", 36, out, 16);
  TEST_ASSERT_EQUAL_STRING("abcdefghijkl...", out);
  printable("caf\xc3\xa9", 5, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("caf??", out);
}

// ---- Text -----------------------------------------------------------------

static void test_html_is_escaped() {
  char out[64];
  TEST_ASSERT_TRUE(htmlEscape("<b>\"Tom's\" & co</b>", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("&lt;b&gt;&quot;Tom&#39;s&quot; &amp; co&lt;/b&gt;", out);
  TEST_ASSERT_FALSE(htmlEscape("<<<<", out, 8));
  TEST_ASSERT_EQUAL_STRING("&lt;", out);
}

static void test_hex_and_comparison() {
  const uint8_t bytes[] = {0x00, 0xAB, 0x7F};
  char hex[7];
  hexEncode(bytes, 3, hex);
  TEST_ASSERT_EQUAL_STRING("00ab7f", hex);
  TEST_ASSERT_TRUE(sameText("abc", "abc"));
  TEST_ASSERT_FALSE(sameText("abc", "abd"));
  TEST_ASSERT_FALSE(sameText("abc", "abcd"));
}

static void test_a_mark_split_between_blocks_is_found() {
  StreamSearch search("CellarionLightsFirmware");
  const char *a = "xxxxCellarion";
  const char *b = "LightsFirmw";
  const char *c = "are/1.0.0";
  search.feed((const uint8_t *)a, strlen(a));
  search.feed((const uint8_t *)b, strlen(b));
  TEST_ASSERT_FALSE(search.found());
  search.feed((const uint8_t *)c, strlen(c));
  TEST_ASSERT_TRUE(search.found());

  StreamSearch tricky("aab");
  tricky.feed((const uint8_t *)"aaab", 4);
  TEST_ASSERT_TRUE(tricky.found());
  StreamSearch none("aab");
  none.feed((const uint8_t *)"abab", 4);
  TEST_ASSERT_FALSE(none.found());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_improv_reads_wifi_settings_among_log_lines);
  RUN_TEST(test_improv_refuses_a_bad_checksum_and_malformed_settings);
  RUN_TEST(test_improv_answers_are_built_to_the_spec);
  RUN_TEST(test_the_wait_doubles_up_to_a_minute_with_jitter);
  RUN_TEST(test_the_wait_starts_again_only_after_a_stream_that_held);
  RUN_TEST(test_a_flapping_network_never_passes_25_tries_in_15_minutes);
  RUN_TEST(test_the_servers_retry_after_is_kept);
  RUN_TEST(test_wrong_passwords_close_sign_in_for_longer_and_longer);
  RUN_TEST(test_a_restart_never_opens_signing_in_early);
  RUN_TEST(test_the_first_password_needs_a_boot_press_within_the_window);
  RUN_TEST(test_the_drawing_task_always_leaves_the_loop_its_turn);
  RUN_TEST(test_a_certificate_is_checked_against_its_dates_once_the_time_is_known);
  RUN_TEST(test_the_status_report_carries_the_protocol_fields);
  RUN_TEST(test_the_address_goes_only_to_a_home_server);
  RUN_TEST(test_the_status_report_stays_small);
  RUN_TEST(test_the_first_led_tells_what_set_up_waits_for);
  RUN_TEST(test_signal_looks_differ_by_colour_or_blink);
  RUN_TEST(test_the_power_reserve_covers_every_look_of_the_first_led);
  RUN_TEST(test_text_from_the_server_never_starts_a_line_on_the_serial_port);
  RUN_TEST(test_html_is_escaped);
  RUN_TEST(test_hex_and_comparison);
  RUN_TEST(test_a_mark_split_between_blocks_is_found);
  return UNITY_END();
}
