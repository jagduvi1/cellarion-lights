// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Improv Wi-Fi on the serial port (lc::improv has the packets): right after
// installing from the browser, the installer page offers "Connect to Wi-Fi",
// sends the network here, and gets the address of the device's page back.
// Whoever holds the USB cable is at the board, so no password is asked.
#pragma once

namespace improvserial {

void loop();

}  // namespace improvserial
