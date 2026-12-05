// SPDX-License-Identifier: AGPL-3.0-or-later
//
// When the device reports its status (POST /api/lights/status; the body is
// lc::buildStatus).
//
// Each report counts against the server's limits: 30 for each token in 15
// minutes, and the per-address limit the whole household shares (200 in 15
// minutes on Cellarion). So, to a server on the internet (https): when the
// stream opens (at most once in 10 minutes), after a change of settings (at
// most once a minute), and every 6 hours. To a server on the home network
// (plain http) also every minute and shortly after each new frame, for the
// stand-in server's power test. Only while the stream is open: then the
// server is there and the token good, so a report never waits on a dead
// server.
#pragma once

namespace report {

void loop();
void streamOpened();
void settingsChanged();
void frameShown();

}  // namespace report
