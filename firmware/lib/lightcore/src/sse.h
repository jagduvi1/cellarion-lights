// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Reading the stream's bytes: the HTTP response head, chunked transfer
// encoding (a proxy in front of the server uses it), and Server-Sent Events.
// Fed byte by byte from whatever the socket delivered, so an event split
// over any number of reads comes out whole.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>

#include "lc_limits.h"

namespace lc {

// The status line and the headers the stream needs.
class HttpHead {
 public:
  void reset();
  // One byte. True once the blank line that ends the headers has been read.
  bool feed(char c);
  int status() const { return status_; }
  bool chunked() const { return chunked_; }
  uint32_t retryAfterS() const { return retryAfterS_; }  // 0 when not given
  bool json() const { return json_; }  // Content-Type: application/json

 private:
  void line();
  std::string line_;
  bool gotStatus_ = false;
  int status_ = 0;
  bool chunked_ = false;
  uint32_t retryAfterS_ = 0;
  bool json_ = false;
};

// What the answer to the stream's request asks of the device.
enum StreamAnswer : uint8_t {
  ANSWER_OPEN,     // 200: the stream is open
  ANSWER_REFUSED,  // the server refused the token: retrying soon does not help
  ANSWER_BUSY,     // 429: wait Retry-After, or a minute
  ANSWER_RETRY,    // anything else: try again with the usual backoff
};
// 401 and 403 refuse the token. A 404 refuses it only when it is the server's
// own JSON answer (no controller belongs to the token); a 404 without JSON
// comes from a proxy in front of the server, which answers that while the
// server restarts, so it is retried like no answer at all.
StreamAnswer streamAnswer(const HttpHead &head);

// The body: events out of (possibly chunked) bytes.
class SseReader {
 public:
  // `event` is "" when the event had no name ("message" in the spec).
  typedef void (*Handler)(void *context, const char *event, const char *data, size_t length);

  static const size_t MAX_LINE = 20 * 1024;  // a frame is at most 16 kB
  // The data of one event, all its data lines together: a frame at most.
  static const size_t MAX_EVENT = MAX_FRAME_BYTES;

  enum Result { READING, ENDED, TOO_LONG };

  void begin(bool chunked, Handler handler, void *context);
  // One byte. ENDED: the server ended the stream (a chunk of size 0).
  // TOO_LONG: a line, or the data of an event, longer than any frame. After
  // either, begin() again.
  Result feed(char c);
  // Give the buffers back (after a large frame, between connections).
  void release();

 private:
  enum Chunk { RAW, SIZE, SIZE_EXT, DATA, DATA_END };
  Result body(char c);
  Result line();

  Handler handler_ = nullptr;
  void *context_ = nullptr;
  Chunk chunk_ = RAW;
  uint32_t chunkLeft_ = 0;
  uint8_t sizeDigits_ = 0;
  std::string line_, event_, data_;
  bool hasData_ = false;
};

}  // namespace lc
