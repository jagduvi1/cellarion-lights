// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The device's own page, on the home network and on the set-up network.
//
// Before a password is chosen it only offers to choose one, and only to
// someone who presses the board's BOOT button (auth.h). After that, every
// page and every change needs a signed-in session, and every form carries the
// session's token against cross-site requests. A POST must come from the
// device's own page (its Origin, when the browser sends one), and the page
// answers only to its own names (lc::pageHostAllowed: an IP address, the
// device's name, or that name under a home-network domain), so a web page
// that points a name of its own at the device (DNS rebinding) is turned away.
// On the set-up network any other name is sent to the page, which is what
// makes a phone open it.
#pragma once

namespace web {

void begin();
void loop();

}  // namespace web
