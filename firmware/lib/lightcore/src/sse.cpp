// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sse.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace lc {

// ---- The response head --------------------------------------------------------

void HttpHead::reset() {
  line_.clear();
  gotStatus_ = false;
  status_ = 0;
  chunked_ = false;
  retryAfterS_ = 0;
  json_ = false;
}

static bool startsWithNoCase(const std::string &s, const char *prefix) {
  const size_t n = strlen(prefix);
  if (s.size() < n) return false;
  for (size_t i = 0; i < n; i++)
    if (tolower((unsigned char)s[i]) != prefix[i]) return false;
  return true;
}

void HttpHead::line() {
  if (!gotStatus_) {  // "HTTP/1.1 200 OK"
    gotStatus_ = true;
    const size_t space = line_.find(' ');
    status_ = space == std::string::npos ? 0 : atoi(line_.c_str() + space + 1);
    return;
  }
  if (startsWithNoCase(line_, "transfer-encoding:")) {
    std::string value = line_.substr(18);
    for (char &c : value) c = (char)tolower((unsigned char)c);
    if (value.find("chunked") != std::string::npos) chunked_ = true;
  } else if (startsWithNoCase(line_, "retry-after:")) {
    const long s = atol(line_.c_str() + 12);
    if (s > 0 && s <= 3600) retryAfterS_ = (uint32_t)s;
  } else if (startsWithNoCase(line_, "content-type:")) {
    size_t at = 13;
    while (at < line_.size() && line_[at] == ' ') at++;
    json_ = startsWithNoCase(line_.substr(at), "application/json");
  }
}

StreamAnswer streamAnswer(const HttpHead &head) {
  switch (head.status()) {
    case 200: return ANSWER_OPEN;
    case 401:
    case 403: return ANSWER_REFUSED;
    case 404: return head.json() ? ANSWER_REFUSED : ANSWER_RETRY;
    case 429: return ANSWER_BUSY;
    default: return ANSWER_RETRY;
  }
}

bool HttpHead::feed(char c) {
  if (c == '\r') return false;
  if (c != '\n') {
    if (line_.size() < 512) line_ += c;
    return false;
  }
  if (line_.empty() && gotStatus_) return true;  // the blank line: the headers are over
  line();
  line_.clear();
  return false;
}

// ---- The body ---------------------------------------------------------------------

void SseReader::begin(bool chunked, Handler handler, void *context) {
  handler_ = handler;
  context_ = context;
  chunk_ = chunked ? SIZE : RAW;
  chunkLeft_ = 0;
  sizeDigits_ = 0;
  line_.clear();
  event_.clear();
  data_.clear();
  hasData_ = false;
}

void SseReader::release() {
  std::string().swap(line_);
  std::string().swap(data_);
}

// One line of the event stream. A blank line ends an event.
SseReader::Result SseReader::line() {
  if (line_.empty()) {
    if (hasData_ && handler_) handler_(context_, event_.c_str(), data_.c_str(), data_.size());
    event_.clear();
    data_.clear();
    hasData_ = false;
    return READING;
  }
  if (line_[0] == ':') return READING;  // a comment: the heartbeat
  const size_t colon = line_.find(':');
  const std::string field = colon == std::string::npos ? line_ : line_.substr(0, colon);
  size_t from = colon == std::string::npos ? line_.size() : colon + 1;
  if (from < line_.size() && line_[from] == ' ') from++;
  if (field == "event") {
    event_.assign(line_, from, std::string::npos);
  } else if (field == "data") {
    // Many data lines without the blank line that ends the event would
    // otherwise grow the event until the memory runs out.
    if (data_.size() + (hasData_ ? 1 : 0) + (line_.size() - from) > MAX_EVENT) return TOO_LONG;
    if (hasData_) data_ += '\n';
    data_.append(line_, from, std::string::npos);
    hasData_ = true;
  }
  // "id", "retry" and fields this firmware does not know: ignored.
  return READING;
}

SseReader::Result SseReader::body(char c) {
  if (c == '\r') return READING;
  if (c == '\n') {
    const Result r = line();
    line_.clear();
    return r;
  }
  if (line_.size() >= MAX_LINE) return TOO_LONG;
  line_ += c;
  return READING;
}

// Chunked transfer encoding: "<size in hex>[;extension]\r\n<size bytes>\r\n",
// again and again. A size of 0 ends the stream.
SseReader::Result SseReader::feed(char c) {
  switch (chunk_) {
    case RAW:
      return body(c);
    case SIZE:
    case SIZE_EXT:
      if (c == '\n') {
        if (sizeDigits_ == 0) return READING;  // a stray blank line
        sizeDigits_ = 0;
        if (chunkLeft_ == 0) return ENDED;
        chunk_ = DATA;
      } else if (chunk_ == SIZE && isxdigit((unsigned char)c) && sizeDigits_ < 8) {
        chunkLeft_ = chunkLeft_ * 16 + (uint32_t)(isdigit((unsigned char)c) ? c - '0' : tolower(c) - 'a' + 10);
        sizeDigits_++;
      } else if (c == ';') {
        chunk_ = SIZE_EXT;
      }
      return READING;
    case DATA: {
      const Result r = body(c);
      if (--chunkLeft_ == 0) chunk_ = DATA_END;
      return r;
    }
    case DATA_END:
      if (c == '\n') {
        chunk_ = SIZE;
        chunkLeft_ = 0;
      }
      return READING;
  }
  return READING;
}

}  // namespace lc
