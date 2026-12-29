// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The device's settings and the rules they keep.
//
// Everything that describes the physical build lives on the device: which
// pins the strips are on, how many LEDs they have, their colour order and how
// the strips are powered. Cellarion never sets these; it shows what the device
// reports.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lc_limits.h"

namespace lc {

enum PowerMode : uint8_t { POWER_USB = 0, POWER_SUPPLY = 1 };

// The board's own USB socket and traces: what may pass through the board to
// the strip when the charger is plugged into the board.
const uint16_t USB_BUDGET_MA = 500;
// With its own supply the strips may use this share of what the supply is
// rated for; the rest is headroom, and the board when it is fed from it too.
const uint8_t SUPPLY_SHARE_PCT = 85;

// The least a dark LED and a colour of an LED at full are taken to draw. Real
// 5 V and 12 V strips draw more (about 1 mA dark, 12 to 20 mA a colour); a
// smaller figure would let the power budget believe a lit strip draws almost
// nothing.
const uint16_t MIN_IDLE_UA = 300;
const uint8_t MIN_CHANNEL_MA = 5;

struct OutputCfg {
  uint8_t pin;
  uint16_t leds;
  char order[5];  // "GRB", "GRBW"…
  uint8_t relay;  // GPIO of a relay that powers this strip, or NO_RELAY
};

// No GPIO on any chip has this number.
const uint8_t NO_RELAY = 255;

struct Settings {
  char server[128];  // "https://cellarion.app", no slash at the end
  char token[96];
  uint8_t outputCount;  // 1 to MAX_OUTPUTS
  OutputCfg outputs[MAX_OUTPUTS];
  bool relayLow;       // the relays close on a low signal
  uint8_t powerMode;
  uint16_t supplyMa;   // the supply's rating, POWER_SUPPLY only
  uint8_t maxLevel;    // top brightness, 1 to 100
  uint16_t idleUa;     // one dark LED, µA
  uint8_t channelMa;   // one colour of one LED at full, mA
};

// The most the strips together may draw, in mA.
uint16_t budgetMa(const Settings &s);

void defaultSettings(Settings &s);

// Bring stored values inside what the firmware can do: an unknown order
// becomes GRB, a pin that cannot drive a strip the default pin, counts are
// clamped. Used on every load, so a value typed into an older firmware can
// never stop this one.
void sanitize(Settings &s);

// ---- Pins ---------------------------------------------------------------

// The pin output 0 uses unless told otherwise.
uint8_t defaultPin();
// The BOOT button, read for the forgotten-password reset.
uint8_t bootButtonPin();
// Whether a GPIO can drive a strip on this chip: not a flash pin, not an
// input-only pin, not the serial port, not the BOOT button.
bool pinUsable(int pin);
// Usable, but it decides how the chip starts (a strapping pin): a strip or a
// level shifter on it can stop the board from starting. Never suggested.
bool pinDiscouraged(int pin);
// Usable pins, for the page.
const uint8_t *usablePins(size_t &count);

// ---- The server ---------------------------------------------------------

struct ServerUrl {
  bool https;
  char host[100];
  uint16_t port;
  char base[64];  // a path in front of /api, without a slash at the end
};

// "http[s]://host[:port][/base]". IPv4 addresses and names; no user info,
// query or fragment.
bool parseServerUrl(const char *url, ServerUrl &out);

enum HostKind { HOST_PRIVATE_IP, HOST_PUBLIC_IP, HOST_LOCAL_NAME, HOST_NAME };
HostKind hostKind(const char *host);

// 10/8, 172.16/12, 192.168/16, 169.254/16, 127/8 (a.b.c.d as (a << 24) | …).
bool isPrivateIPv4(uint32_t ip);
bool parseIPv4(const char *text, uint32_t &ip);

// `name` (lower case) is or ends in a domain that exists only on a home
// network: .local (mDNS), .lan, .home, .internal, .home.arpa, .localdomain.
// None of them can be registered on the internet.
bool homeSuffix(const char *name);

// Remove spaces around it and slashes at the end.
void trimServer(char *url);

// What is wrong with a server address, for the page; nullptr when it is
// fine. Plain http to an internet address is refused here; a name is
// checked again when it is looked up (the token never travels in plain http
// to a public address).
const char *serverProblem(const char *url);

// The token stays only while the server's scheme, host and port stay the
// same, so a saved token is never sent to a server it was not entered for,
// nor over plain http when it was entered for https.
bool sameServer(const char *urlA, const char *urlB);

const char *tokenProblem(const char *token);

// What is wrong with a set of outputs, written into `buf`; false when fine.
bool outputsProblem(const OutputCfg *outputs, uint8_t count, char *buf, size_t size);

}  // namespace lc
