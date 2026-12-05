// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Opening a connection to the server, for the stream and the status report.
// The one place that decides where the token may go:
//   - https: the certificate must chain to the built-in roots and name the
//     host, and be within its dates once the time is known (tls.h);
//   - plain http: the name is looked up first, and the connection is made
//     only to an address on the home network (10/8, 172.16/12, 192.168/16,
//     169.254/16, 127/8). A token never travels unencrypted to the internet.
#pragma once

#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "settings.h"

namespace uplink {

// The client to use, or nullptr with `error` set (plain English, for the
// page and the status report; it stays valid until the next call).
Client *open(const lc::ServerUrl &url, WiFiClient &plain, WiFiClientSecure &tls, uint32_t timeoutMs,
             const char *&error);

// The request line and the headers every request carries. The Host header
// names the port only when it is not the default one. False, and nothing
// written, when they would not fit.
bool writeHead(Client &client, const char *method, const lc::ServerUrl &url, const char *path, const char *token);

}  // namespace uplink
