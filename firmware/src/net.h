// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Wi-Fi: joining the home network, and the set-up network when it cannot.
//
// With a saved network the device joins it. Its own open network
// "cellarion-lights" (the set-up network, with the settings page behind a
// captive portal: every name answers with the device) opens
//   - when the saved network cannot be joined within 30 seconds of starting
//     (or of being given a new network), so a device that never reached its
//     network since it started can always be set up again;
//   - after it has been joined, only when it has been gone for 30 minutes.
//     A router that restarts, or a short outage, does not put an open network
//     on the air; a network whose name or password changed is the case for
//     the set-up network, and unplugging the device brings it up within 30
//     seconds.
// While the set-up network is open the device keeps trying the saved network
// (every 30 seconds, every 2 minutes while a phone is on it: a try makes the
// set-up network falter for a moment), and closes the set-up network as soon
// as it is back. A phone on it never stops the tries. Without a saved network
// the set-up network stays open.
//
// The set-up network is open (no Wi-Fi password): the page behind it asks
// for the same password as at home, and the first password needs the board's
// BOOT button (auth.h). Its address is 192.168.N.1, with N from 4 to 35 taken
// from the board's MAC address, so two devices' set-up pages are not the same
// web site to a phone (cookies and saved passwords stay apart).
//
// A new network given on the set-up page is tried while the set-up network
// stays up, so the page can show the new address; the set-up network closes
// a minute after the device has joined.
//
// Once on a network the device asks pool.ntp.org for the time, to check the
// dates of the server's certificate (certdates.h).
#pragma once

#include <IPAddress.h>
#include <stdint.h>

namespace net {

void begin(const char *hostname);
void loop();

bool online();       // joined the home network, with an address
bool portalOpen();   // the set-up network is up
// The device's page can be reached: on the home network or the set-up one.
bool pageReachable();

bool hasSavedNetwork();
const char *savedSsid();
int rssi();
IPAddress ip();
IPAddress portalIp();

// Try this network (from the page or Improv). Saved at once.
void join(const char *ssid, const char *password);
enum JoinResult { JOIN_NONE, JOIN_PENDING, JOIN_OK, JOIN_FAILED };
JoinResult joinResult();

// Forget the saved network (factory reset).
void forget();

}  // namespace net
