// SPDX-License-Identifier: AGPL-3.0-or-later
#include "stream.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "backoff.h"
#include "log.h"
#include "settings.h"
#include "sse.h"
#include "textutil.h"
#include "tls.h"
#include "uplink.h"

namespace stream {

enum Phase { IDLE, HEADERS, BODY };

static const uint32_t SILENCE_MS = 90000;
static const uint32_t REFUSED_WAIT_MS = 30UL * 60 * 1000;
static const uint32_t BUSY_WAIT_MS = 60000;

static Handler handler = nullptr;
static WiFiClient plain;
static WiFiClientSecure tls;
static Client *client = nullptr;
static lc::ServerUrl url;
static char token[96];
static bool configured = false;

static Phase phase = IDLE;
static lc::StreamState shown = lc::STREAM_IDLE;
static lc::Backoff backoff;
static lc::HttpHead head;
static lc::SseReader reader;
static uint32_t nextTry = 0;
static uint32_t lastHeard = 0;
static uint32_t openedAt = 0;  // 0 until the server said 200
static uint32_t helloAt = 0;   // 0 until "hello"
static uint32_t reconnectCount = 0;
static bool datesChecked = false;  // the server's certificate dates (certdates.h)
static char error[120] = "";

static void setError(const char *text) {
  strncpy(error, text, sizeof(error) - 1);
  error[sizeof(error) - 1] = '\0';
}

static void closeStream() {
  if (client) client->stop();
  client = nullptr;
  phase = IDLE;
  openedAt = 0;
  helloAt = 0;
  reader.release();
}

// Close, and plan the next try. `waitMs` 0: the usual backoff.
static void drop(const char *why, lc::StreamState state, uint32_t waitMs = 0) {
  const uint32_t now = millis();
  const uint32_t lived = openedAt ? now - openedAt : 0;
  if (helloAt) reconnectCount++;
  closeStream();
  shown = state;
  setError(why);
  const uint32_t wait = waitMs ? backoff.waitAtLeast(now, waitMs) : backoff.ended(now, lived, esp_random());
  nextTry = now + wait;
  LOG("[stream] %s; next try in %lu s", why, (unsigned long)(wait / 1000));
}

static void onEvent(void *, const char *event, const char *data, size_t length) {
  if (strcmp(event, "hello") == 0) {
    helloAt = millis();
    shown = lc::STREAM_UP;
    char said[100];
    lc::printable(data, length, said, sizeof(said));  // the server's words, never a line of their own
    LOG("[stream] connected: %s", said);
  }
  if (handler) handler(event, data, length);
}

static void connect() {
  backoff.tried(millis());
  shown = lc::STREAM_CONNECTING;
  LOG("[stream] connecting to %s:%u%s", url.host, url.port, url.https ? " (https)" : "");
  const char *why = nullptr;
  client = uplink::open(url, plain, tls, 10000, why);
  if (!client) {
    drop(why ? why : "Could not connect", lc::STREAM_UNREACHED);
    return;
  }
  datesChecked = !url.https || checkCertificateDates(tls) == CERT_DATES_OK;
  if (!datesChecked) LOG("[stream] the time is not known yet: the certificate's dates are checked once it is");
  if (!uplink::writeHead(*client, "GET", url, "/api/lights/stream", token)) {
    drop("The server address is too long for a request", lc::STREAM_UNREACHED);
    return;
  }
  client->print("Accept: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n\r\n");
  head.reset();
  phase = HEADERS;
  lastHeard = millis();
}

static void headersDone() {
  const int status = head.status();
  char why[64];
  switch (lc::streamAnswer(head)) {
    case lc::ANSWER_OPEN:
      phase = BODY;
      openedAt = millis();
      reader.begin(head.chunked(), onEvent, nullptr);
      return;
    case lc::ANSWER_REFUSED:
      snprintf(why, sizeof(why), "The server refused the token (%d)", status);
      drop(why, lc::STREAM_REFUSED, REFUSED_WAIT_MS);
      return;
    case lc::ANSWER_BUSY:
      drop("The server is busy (429)", lc::STREAM_UNREACHED,
           head.retryAfterS() ? head.retryAfterS() * 1000UL : BUSY_WAIT_MS);
      return;
    case lc::ANSWER_RETRY:
      snprintf(why, sizeof(why), "The server answered %d", status);
      drop(why, lc::STREAM_UNREACHED);
      return;
  }
}

void begin(Handler h) { handler = h; }

void configure(const char *server, const char *tok) {
  closeStream();
  configured = server[0] && tok[0] && lc::parseServerUrl(server, url);
  strncpy(token, tok, sizeof(token) - 1);
  token[sizeof(token) - 1] = '\0';
  backoff = lc::Backoff();
  nextTry = millis();
  shown = configured ? lc::STREAM_CONNECTING : lc::STREAM_IDLE;
  setError(configured ? "" : "No server address or token saved yet");
}

void stop() {
  closeStream();
  configured = false;
  shown = lc::STREAM_IDLE;
  setError("Stopped for a firmware update");
}

lc::StreamState state() { return shown; }
bool up() { return phase == BODY && helloAt != 0; }
const char *lastError() { return up() ? "" : error; }
const char *lastProblem() { return error; }
uint32_t reconnects() { return reconnectCount; }
uint32_t upSinceMs() { return helloAt; }

void loop(bool wifiUp) {
  const uint32_t now = millis();
  if (!configured) return;
  if (!wifiUp) {
    if (phase != IDLE) drop("The Wi-Fi dropped", lc::STREAM_UNREACHED);
    return;
  }
  if (phase == IDLE) {
    if ((int32_t)(now - nextTry) >= 0) connect();
    return;
  }
  if (!client->connected() && !client->available()) {
    drop("The connection closed", lc::STREAM_UNREACHED);
    return;
  }
  if (now - lastHeard > SILENCE_MS) {
    drop("Nothing heard for 90 s", lc::STREAM_UNREACHED);
    return;
  }
  if (!datesChecked) {  // opened before the clock was set: check now that it may be
    const CertDates d = checkCertificateDates(tls);
    if (d == CERT_DATES_BAD) {
      drop(CERT_DATES_BAD_TEXT, lc::STREAM_UNREACHED);
      return;
    }
    datesChecked = d == CERT_DATES_OK;
  }
  // A bounded bite each time round, read in blocks: over TLS a byte-at-a-time
  // read costs a decrypt call per byte. The page and Improv stay answered
  // while a large frame arrives.
  uint8_t buf[512];
  for (int bites = 8; bites > 0; bites--) {
    const int ready = client->available();
    if (ready <= 0) break;
    const int n = client->read(buf, ready < (int)sizeof(buf) ? ready : (int)sizeof(buf));
    if (n <= 0) break;
    lastHeard = now;
    for (int i = 0; i < n; i++) {
      if (phase == HEADERS) {
        if (head.feed((char)buf[i])) headersDone();
      } else {
        const lc::SseReader::Result r = reader.feed((char)buf[i]);
        if (r == lc::SseReader::ENDED) drop("The server ended the stream", lc::STREAM_UNREACHED);
        else if (r == lc::SseReader::TOO_LONG) drop("An event longer than a frame may be", lc::STREAM_UNREACHED);
      }
      if (phase == IDLE) return;  // dropped while reading
    }
  }
}

}  // namespace stream
