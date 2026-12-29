// SPDX-License-Identifier: AGPL-3.0-or-later
#include "store.h"

#include <Preferences.h>

namespace store {

static const char *NAMESPACE = "lights";

// A text setting, or `fallback` when it was never saved. Asked first because
// the library logs an error for a text key that is not there.
static void readText(Preferences &p, const char *key, char *to, size_t size, const char *fallback) {
  const String value = p.isKey(key) ? p.getString(key, fallback) : String(fallback);
  strncpy(to, value.c_str(), size - 1);
  to[size - 1] = '\0';
}

// Output 0 keeps the test firmware's key names; the others get a number.
static void outputKey(char *key, size_t size, const char *base, uint8_t output) {
  if (output == 0) snprintf(key, size, "%s", base);
  else snprintf(key, size, "%s%u", base, output);
}

void load(lc::Settings &s) {
  lc::defaultSettings(s);
  Preferences p;
  if (!p.begin(NAMESPACE, true)) {  // nothing saved yet
    lc::sanitize(s);
    return;
  }
  readText(p, "server", s.server, sizeof(s.server), "");
  readText(p, "token", s.token, sizeof(s.token), "");
  s.outputCount = p.getUChar("outputs", 1);
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    char key[12];
    lc::OutputCfg &out = s.outputs[o];
    outputKey(key, sizeof(key), "pin", o);
    out.pin = p.getUChar(key, out.pin);
    outputKey(key, sizeof(key), "leds", o);
    out.leds = p.getUShort(key, out.leds);
    outputKey(key, sizeof(key), "order", o);
    char order[sizeof(out.order)];
    readText(p, key, order, sizeof(order), out.order);
    memcpy(out.order, order, sizeof(order));
    outputKey(key, sizeof(key), "relay", o);
    out.relay = p.getUChar(key, lc::NO_RELAY);
  }
  s.relayLow = p.getBool("relayLow", false);
  if (p.isKey("power")) {
    s.powerMode = p.getUChar("power", lc::POWER_USB);
    s.supplyMa = p.getUShort("supplyMa", s.supplyMa);
  } else {
    // The test firmware kept only the budget: 500 is USB through the board,
    // anything else a supply that gives the same budget.
    const uint16_t budget = p.getUShort("budget", lc::USB_BUDGET_MA);
    if (budget != lc::USB_BUDGET_MA) {
      s.powerMode = lc::POWER_SUPPLY;
      s.supplyMa = (uint16_t)(((uint32_t)budget * 100 + lc::SUPPLY_SHARE_PCT - 1) / lc::SUPPLY_SHARE_PCT);
    }
  }
  s.maxLevel = p.getUChar("maxLevel", s.maxLevel);
  s.idleUa = p.getUShort("idleUa", s.idleUa);
  s.channelMa = p.getUChar("channelMa", s.channelMa);
  p.end();
  lc::sanitize(s);
}

void saveServer(const lc::Settings &s) {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.putString("server", s.server);
  p.putString("token", s.token);
  p.end();
}

void saveStrips(const lc::Settings &s) {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.putUChar("outputs", s.outputCount);
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    char key[12];
    const lc::OutputCfg &out = s.outputs[o];
    outputKey(key, sizeof(key), "pin", o);
    p.putUChar(key, out.pin);
    outputKey(key, sizeof(key), "leds", o);
    p.putUShort(key, out.leds);
    outputKey(key, sizeof(key), "order", o);
    p.putString(key, out.order);
    outputKey(key, sizeof(key), "relay", o);
    p.putUChar(key, out.relay);
  }
  p.putBool("relayLow", s.relayLow);
  p.end();
}

void savePower(const lc::Settings &s) {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.putUChar("power", s.powerMode);
  p.putUShort("supplyMa", s.supplyMa);
  p.putUShort("budget", lc::budgetMa(s));  // what the test firmware reads
  p.putUChar("maxLevel", s.maxLevel);
  p.putUShort("idleUa", s.idleUa);
  p.putUChar("channelMa", s.channelMa);
  p.end();
}

void clearToken() {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.putString("token", "");
  p.end();
}

bool loadPassword(Password &pw) {
  Preferences p;
  if (!p.begin(NAMESPACE, true)) return false;
  const bool ok = p.isKey("pwSalt") && p.isKey("pwHash") &&
                  p.getBytes("pwSalt", pw.salt, sizeof(pw.salt)) == sizeof(pw.salt) &&
                  p.getBytes("pwHash", pw.hash, sizeof(pw.hash)) == sizeof(pw.hash);
  pw.iterations = p.getUInt("pwIter", 0);
  p.end();
  return ok && pw.iterations > 0;
}

void savePassword(const Password &pw) {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.putBytes("pwSalt", pw.salt, sizeof(pw.salt));
  p.putBytes("pwHash", pw.hash, sizeof(pw.hash));
  p.putUInt("pwIter", pw.iterations);
  p.end();
}

void clearPassword() {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.remove("pwSalt");
  p.remove("pwHash");
  p.remove("pwIter");
  p.end();
}

void eraseAll() {
  Preferences p;
  p.begin(NAMESPACE, false);
  p.clear();
  p.end();
}

}  // namespace store
