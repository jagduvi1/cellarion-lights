// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The live connection to Cellarion: GET /api/lights/stream, Server-Sent Events.
//
// Written by hand over a plain or a TLS socket because the stream never ends:
// the response is read as it arrives, in blocks of 512 bytes (over TLS a
// byte-at-a-time read costs a decrypt call per byte), chunked transfer
// encoding is undone (a proxy in front of the server uses it), and each
// complete event is handed on.
//
// The rules of the protocol it keeps:
//   - reconnect when nothing was heard for 90 seconds (the server sends a
//     heartbeat comment every 25);
//   - wait before each new try as backoff.h says (1 s doubling to 60, with
//     jitter and a cap on tries);
//   - 429: wait as long as Retry-After says;
//   - 401, 403, 404: the token was refused; try again only every 30 minutes,
//     and say so on the page;
//   - an event longer than a frame may be ends the connection;
//   - https: a certificate outside its dates ends it too, also one opened
//     before the device knew the time (certdates.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "signals.h"

namespace stream {

// `event` is the event's name ("frame"), `data` its data.
typedef void (*Handler)(const char *event, const char *data, size_t length);

void begin(Handler handler);

// Connect to this server with this token from now on (the old stream, if
// any, is closed). An empty server or token: nothing to connect to.
void configure(const char *server, const char *token);

// Close and stay closed until configure() (during a firmware upload).
void stop();

void loop(bool wifiUp);

lc::StreamState state();
bool up();  // "hello" arrived on the open stream
// What keeps it from being up; "" when it is up.
const char *lastError();
// Why the last connection ended or failed, also while up again (the status
// report's lastError); "" when nothing went wrong since start.
const char *lastProblem();
uint32_t reconnects();
uint32_t upSinceMs();

}  // namespace stream
