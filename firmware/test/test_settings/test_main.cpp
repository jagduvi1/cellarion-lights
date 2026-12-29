// SPDX-License-Identifier: AGPL-3.0-or-later
// Settings, the rules they keep, and where the token may go.
#include <string.h>
#include <unity.h>

#include "settings.h"
#include "webguard.h"

using namespace lc;

void setUp() {}
void tearDown() {}

static void test_defaults_are_one_strip_on_gpio_16_and_usb_power() {
  Settings s;
  defaultSettings(s);
  TEST_ASSERT_EQUAL(1, s.outputCount);
  TEST_ASSERT_EQUAL(16, s.outputs[0].pin);
  TEST_ASSERT_EQUAL_STRING("GRB", s.outputs[0].order);
  TEST_ASSERT_EQUAL(500, budgetMa(s));
  TEST_ASSERT_EQUAL(100, s.maxLevel);
  for (uint8_t o = 0; o < MAX_OUTPUTS; o++) TEST_ASSERT_EQUAL(NO_RELAY, s.outputs[o].relay);
}

static void test_the_test_firmwares_values_come_through_unchanged() {
  Settings s;
  defaultSettings(s);
  s.outputs[0].pin = 16;
  s.outputs[0].leds = 145;
  strcpy(s.outputs[0].order, "GRB");
  sanitize(s);
  TEST_ASSERT_EQUAL(1, s.outputCount);
  TEST_ASSERT_EQUAL(16, s.outputs[0].pin);
  TEST_ASSERT_EQUAL(145, s.outputs[0].leds);
  TEST_ASSERT_EQUAL_STRING("GRB", s.outputs[0].order);
}

static void test_values_the_firmware_cannot_use_are_brought_back() {
  Settings s;
  defaultSettings(s);
  s.outputs[0].pin = 6;  // a flash pin
  s.outputs[0].leds = 0;
  strcpy(s.outputs[0].order, "xyz");
  s.maxLevel = 0;
  s.channelMa = 0;
  s.idleUa = 0;
  sanitize(s);
  TEST_ASSERT_EQUAL(16, s.outputs[0].pin);
  TEST_ASSERT_EQUAL(1, s.outputs[0].leds);
  TEST_ASSERT_EQUAL_STRING("GRB", s.outputs[0].order);
  TEST_ASSERT_EQUAL(1, s.maxLevel);
  // An LED is never taken to draw next to nothing: the budget would not hold.
  TEST_ASSERT_EQUAL(MIN_CHANNEL_MA, s.channelMa);
  TEST_ASSERT_EQUAL(MIN_IDLE_UA, s.idleUa);
}

static void test_a_later_strip_that_cannot_work_is_dropped() {
  Settings s;
  defaultSettings(s);
  s.outputCount = 3;
  s.outputs[0] = {16, 1500, "GRB", NO_RELAY};
  s.outputs[1] = {17, 1000, "grbw", NO_RELAY};
  s.outputs[2] = {18, 10, "GRB", NO_RELAY};
  sanitize(s);
  TEST_ASSERT_EQUAL(2, s.outputCount);  // the third has no LEDs left under 2,048
  TEST_ASSERT_EQUAL(548, s.outputs[1].leds);
  TEST_ASSERT_EQUAL_STRING("GRBW", s.outputs[1].order);

  defaultSettings(s);
  s.outputCount = 2;
  s.outputs[1] = {16, 10, "GRB", NO_RELAY};  // the same pin twice
  sanitize(s);
  TEST_ASSERT_EQUAL(1, s.outputCount);
}

static void test_own_supply_leaves_headroom() {
  Settings s;
  defaultSettings(s);
  s.powerMode = POWER_SUPPLY;
  s.supplyMa = 4000;
  TEST_ASSERT_EQUAL(3400, budgetMa(s));
}

static void test_outputs_are_checked_before_they_are_saved() {
  char why[96];
  OutputCfg ok[] = {{16, 145, "GRB", NO_RELAY}, {17, 60, "GRBW", NO_RELAY}};
  TEST_ASSERT_FALSE(outputsProblem(ok, 2, why, sizeof(why)));
  OutputCfg twice[] = {{16, 145, "GRB", NO_RELAY}, {16, 60, "GRB", NO_RELAY}};
  TEST_ASSERT_TRUE(outputsProblem(twice, 2, why, sizeof(why)));
  TEST_ASSERT_NOT_NULL(strstr(why, "GPIO 16"));
  OutputCfg flash[] = {{7, 145, "GRB", NO_RELAY}};
  TEST_ASSERT_TRUE(outputsProblem(flash, 1, why, sizeof(why)));
  OutputCfg many[] = {{16, 2000, "GRB", NO_RELAY}, {17, 100, "GRB", NO_RELAY}};
  TEST_ASSERT_TRUE(outputsProblem(many, 2, why, sizeof(why)));
  OutputCfg order[] = {{16, 20, "RGX", NO_RELAY}};
  TEST_ASSERT_TRUE(outputsProblem(order, 1, why, sizeof(why)));
}

static void test_a_relay_may_be_shared_but_not_sit_on_a_strips_data_pin() {
  Settings s;
  defaultSettings(s);
  s.outputCount = 2;
  s.outputs[0] = {16, 10, "GRB", 12};
  s.outputs[1] = {17, 10, "GRB", 12};  // shares the relay
  sanitize(s);
  TEST_ASSERT_EQUAL(12, s.outputs[0].relay);
  TEST_ASSERT_EQUAL(12, s.outputs[1].relay);
  s.outputs[1].relay = 16;  // strip 1's data wire
  sanitize(s);
  TEST_ASSERT_EQUAL(NO_RELAY, s.outputs[1].relay);
  s.outputs[0].relay = 7;  // a flash pin
  sanitize(s);
  TEST_ASSERT_EQUAL(NO_RELAY, s.outputs[0].relay);
}

static void test_a_stale_pin_on_an_unused_strip_does_not_clear_a_relay() {
  Settings s;
  defaultSettings(s);
  s.outputs[0] = {16, 10, "GRB", 17};
  s.outputs[3].pin = 17;  // left over from an earlier set-up; strip 4 is not used
  s.outputs[3].relay = 13;
  sanitize(s);
  TEST_ASSERT_EQUAL(17, s.outputs[0].relay);
  TEST_ASSERT_EQUAL(NO_RELAY, s.outputs[3].relay);
}

static void test_a_relay_is_checked_before_it_is_saved() {
  char why[96];
  OutputCfg shared[] = {{16, 10, "GRB", 12}, {17, 10, "GRB", 12}};
  TEST_ASSERT_FALSE(outputsProblem(shared, 2, why, sizeof(why)));
  OutputCfg onData[] = {{16, 10, "GRB", NO_RELAY}, {17, 10, "GRB", 16}};
  TEST_ASSERT_TRUE(outputsProblem(onData, 2, why, sizeof(why)));
  OutputCfg bad[] = {{16, 10, "GRB", 6}};  // a flash pin
  TEST_ASSERT_TRUE(outputsProblem(bad, 1, why, sizeof(why)));
}

static void test_pins() {
  TEST_ASSERT_TRUE(pinUsable(16));
  TEST_ASSERT_TRUE(pinUsable(33));
  TEST_ASSERT_FALSE(pinUsable(0));   // the BOOT button
  TEST_ASSERT_FALSE(pinUsable(1));   // serial
  TEST_ASSERT_FALSE(pinUsable(6));   // flash
  TEST_ASSERT_FALSE(pinUsable(34));  // input only
  TEST_ASSERT_TRUE(pinUsable(12));
  TEST_ASSERT_TRUE(pinDiscouraged(12));
  TEST_ASSERT_TRUE(pinDiscouraged(2));
  TEST_ASSERT_TRUE(pinDiscouraged(15));
  TEST_ASSERT_FALSE(pinDiscouraged(16));
  TEST_ASSERT_EQUAL(0, bootButtonPin());
}

static void test_server_addresses_are_read() {
  ServerUrl u;
  TEST_ASSERT_TRUE(parseServerUrl("https://cellarion.app", u));
  TEST_ASSERT_TRUE(u.https);
  TEST_ASSERT_EQUAL_STRING("cellarion.app", u.host);
  TEST_ASSERT_EQUAL(443, u.port);
  TEST_ASSERT_EQUAL_STRING("", u.base);

  TEST_ASSERT_TRUE(parseServerUrl("http://10.0.0.2:8787", u));
  TEST_ASSERT_FALSE(u.https);
  TEST_ASSERT_EQUAL(8787, u.port);

  TEST_ASSERT_TRUE(parseServerUrl("HTTPS://Cellar.Example.org/cellarion/", u));
  TEST_ASSERT_EQUAL_STRING("cellar.example.org", u.host);
  TEST_ASSERT_EQUAL_STRING("/cellarion", u.base);

  TEST_ASSERT_FALSE(parseServerUrl("ftp://x", u));
  TEST_ASSERT_FALSE(parseServerUrl("cellarion.app", u));
  TEST_ASSERT_FALSE(parseServerUrl("http://", u));
  TEST_ASSERT_FALSE(parseServerUrl("http://a b", u));
  TEST_ASSERT_FALSE(parseServerUrl("https://x:0", u));
  TEST_ASSERT_FALSE(parseServerUrl("https://x:99999", u));
  TEST_ASSERT_FALSE(parseServerUrl("https://x?y=1", u));
  TEST_ASSERT_FALSE(parseServerUrl("https://user@x", u));
}

static void test_plain_http_only_to_the_home_network() {
  TEST_ASSERT_NULL(serverProblem("https://cellarion.app"));
  TEST_ASSERT_NULL(serverProblem("https://203.0.113.5"));
  TEST_ASSERT_NULL(serverProblem("http://10.0.0.2:8787"));
  TEST_ASSERT_NULL(serverProblem("http://10.0.0.2"));
  TEST_ASSERT_NULL(serverProblem("http://nas.local:5000"));
  TEST_ASSERT_NULL(serverProblem(""));
  TEST_ASSERT_NOT_NULL(serverProblem("http://203.0.113.5"));
  TEST_ASSERT_NOT_NULL(serverProblem("http://8.8.8.8:80"));
  TEST_ASSERT_NOT_NULL(serverProblem("cellarion.app"));
  TEST_ASSERT_EQUAL(HOST_PRIVATE_IP, hostKind("172.20.1.1"));
  TEST_ASSERT_EQUAL(HOST_PUBLIC_IP, hostKind("172.32.1.1"));
  TEST_ASSERT_EQUAL(HOST_PRIVATE_IP, hostKind("169.254.3.4"));
  TEST_ASSERT_EQUAL(HOST_LOCAL_NAME, hostKind("nas"));
  TEST_ASSERT_EQUAL(HOST_LOCAL_NAME, hostKind("cellar.home.arpa"));
  TEST_ASSERT_EQUAL(HOST_NAME, hostKind("cellarion.app"));
  uint32_t ip;
  TEST_ASSERT_FALSE(parseIPv4("1.2.3", ip));
  TEST_ASSERT_FALSE(parseIPv4("1.2.3.256", ip));
  TEST_ASSERT_FALSE(parseIPv4("1.2.3.4.5", ip));
}

static void test_a_saved_token_stays_only_with_the_same_scheme_host_and_port() {
  TEST_ASSERT_TRUE(sameServer("https://cellarion.app", "https://CELLARION.app/"));
  TEST_ASSERT_TRUE(sameServer("https://cellarion.app", "https://cellarion.app:443/base"));
  TEST_ASSERT_TRUE(sameServer("http://10.0.0.2:8787", "http://10.0.0.2:8787"));
  // https to http on the same host: the token would travel unencrypted.
  TEST_ASSERT_FALSE(sameServer("https://10.0.0.2", "http://10.0.0.2"));
  TEST_ASSERT_FALSE(sameServer("https://cellarion.app", "http://cellarion.app:443"));
  // Another port is another server.
  TEST_ASSERT_FALSE(sameServer("http://10.0.0.2:8787", "http://10.0.0.2:8788"));
  TEST_ASSERT_FALSE(sameServer("https://cellarion.app", "https://cellarion.app.evil.example"));
  TEST_ASSERT_FALSE(sameServer("https://cellarion.app", ""));
}

static void test_the_page_answers_only_to_its_own_names() {
  const char *name = "cellarion-lights-1a2b";
  TEST_ASSERT_TRUE(pageHostAllowed("10.0.0.5", name));
  TEST_ASSERT_TRUE(pageHostAllowed("192.168.17.1:80", name));
  TEST_ASSERT_TRUE(pageHostAllowed("cellarion-lights-1a2b", name));
  TEST_ASSERT_TRUE(pageHostAllowed("Cellarion-Lights-1A2B.local", name));
  TEST_ASSERT_TRUE(pageHostAllowed("cellarion-lights-1a2b.lan", name));
  TEST_ASSERT_TRUE(pageHostAllowed("cellarion-lights-1a2b.home.arpa:80", name));
  TEST_ASSERT_TRUE(pageHostAllowed("cellarion-lights-1a2b.localdomain", name));
  // A name of the internet pointed at the device (DNS rebinding).
  TEST_ASSERT_FALSE(pageHostAllowed("cellarion-lights-1a2b.attacker.example", name));
  TEST_ASSERT_FALSE(pageHostAllowed("cellarion-lights-1a2b.lan.attacker.example", name));
  TEST_ASSERT_FALSE(pageHostAllowed("cellarion-lights-1a2bx.lan", name));
  TEST_ASSERT_FALSE(pageHostAllowed("attacker.example", name));
  TEST_ASSERT_FALSE(pageHostAllowed("", name));
  TEST_ASSERT_FALSE(pageHostAllowed("10.0.0.5:80x", name));
  TEST_ASSERT_FALSE(pageHostAllowed("10.0.0.5:", name));
  TEST_ASSERT_FALSE(pageHostAllowed("[::1]", name));
  // Too long to be a name: refused whole, never cut short to an allowed one.
  char longHost[400] = "cellarion-lights-1a2b.";
  while (strlen(longHost) < 240) strcat(longHost, "x.");
  strcat(longHost, "lan");
  const size_t at = strlen(longHost);
  strcat(longHost, ".attacker.example.and.more.labels.to.pass.the.limit");
  TEST_ASSERT_FALSE(pageHostAllowed(longHost, name));
  longHost[at] = '\0';
  TEST_ASSERT_TRUE(pageHostAllowed(longHost, name));
  while (strlen(longHost) < 300) strcat(longHost, "x");
  strcat(longHost, ".lan");
  TEST_ASSERT_FALSE(pageHostAllowed(longHost, name));
}

static void test_a_post_from_another_page_is_refused() {
  TEST_ASSERT_TRUE(originAllowed("", "10.0.0.5"));  // no Origin: curl, an old browser
  TEST_ASSERT_TRUE(originAllowed("http://10.0.0.5", "10.0.0.5"));
  TEST_ASSERT_TRUE(originAllowed("http://Cellarion-Lights-1a2b.local", "cellarion-lights-1a2b.local"));
  TEST_ASSERT_TRUE(originAllowed("http://10.0.0.5:8080", "10.0.0.5:8080"));
  TEST_ASSERT_FALSE(originAllowed("https://attacker.example", "10.0.0.5"));
  TEST_ASSERT_FALSE(originAllowed("null", "10.0.0.5"));
  TEST_ASSERT_FALSE(originAllowed("http://10.0.0.5:8080", "10.0.0.5"));
  TEST_ASSERT_FALSE(originAllowed("https://10.0.0.5", "10.0.0.5"));
}

static void test_tokens_and_addresses_are_tidied() {
  TEST_ASSERT_NULL(tokenProblem("cel_abc123"));
  TEST_ASSERT_NOT_NULL(tokenProblem("cel_abc 123"));
  char url[64] = "  https://cellarion.app/// ";
  trimServer(url);
  TEST_ASSERT_EQUAL_STRING("https://cellarion.app", url);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_one_strip_on_gpio_16_and_usb_power);
  RUN_TEST(test_the_test_firmwares_values_come_through_unchanged);
  RUN_TEST(test_values_the_firmware_cannot_use_are_brought_back);
  RUN_TEST(test_a_later_strip_that_cannot_work_is_dropped);
  RUN_TEST(test_own_supply_leaves_headroom);
  RUN_TEST(test_outputs_are_checked_before_they_are_saved);
  RUN_TEST(test_pins);
  RUN_TEST(test_server_addresses_are_read);
  RUN_TEST(test_plain_http_only_to_the_home_network);
  RUN_TEST(test_a_saved_token_stays_only_with_the_same_scheme_host_and_port);
  RUN_TEST(test_a_relay_may_be_shared_but_not_sit_on_a_strips_data_pin);
  RUN_TEST(test_a_stale_pin_on_an_unused_strip_does_not_clear_a_relay);
  RUN_TEST(test_a_relay_is_checked_before_it_is_saved);
  RUN_TEST(test_the_page_answers_only_to_its_own_names);
  RUN_TEST(test_a_post_from_another_page_is_refused);
  RUN_TEST(test_tokens_and_addresses_are_tidied);
  return UNITY_END();
}
