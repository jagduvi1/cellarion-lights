// SPDX-License-Identifier: AGPL-3.0-or-later
// Reading the stream: the response head, chunked encoding and events, fed in
// pieces of every size, as a socket delivers them.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "sse.h"

using namespace lc;

void setUp() {}
void tearDown() {}

struct Got {
  std::vector<std::string> events, data;
};

static void collect(void *context, const char *event, const char *data, size_t length) {
  Got *got = static_cast<Got *>(context);
  got->events.push_back(event);
  got->data.push_back(std::string(data, length));
}

// The body of the protocol's example stream.
static const char STREAM[] =
    "retry: 5000\r\n\r\n"
    "event: hello\r\n"
    "data: {\"protocol\":1,\"heartbeatS\":25}\r\n\r\n"
    "event: frame\r\n"
    "data: {\"rev\":41,\"ttl\":0,\"layers\":[]}\r\n\r\n"
    ": hb\r\n\r\n"
    "event: frame\n"
    "data: {\"rev\":42}\n\n"
    "event: sparkle\n"
    "data: a\n"
    "data: b\n\n";

static void check(const Got &got) {
  TEST_ASSERT_EQUAL(4, got.events.size());
  TEST_ASSERT_EQUAL_STRING("hello", got.events[0].c_str());
  TEST_ASSERT_EQUAL_STRING("{\"protocol\":1,\"heartbeatS\":25}", got.data[0].c_str());
  TEST_ASSERT_EQUAL_STRING("frame", got.events[1].c_str());
  TEST_ASSERT_EQUAL_STRING("{\"rev\":41,\"ttl\":0,\"layers\":[]}", got.data[1].c_str());
  TEST_ASSERT_EQUAL_STRING("{\"rev\":42}", got.data[2].c_str());
  TEST_ASSERT_EQUAL_STRING("sparkle", got.events[3].c_str());
  TEST_ASSERT_EQUAL_STRING("a\nb", got.data[3].c_str());
}

static void test_events_of_a_plain_body() {
  Got got;
  SseReader reader;
  reader.begin(false, collect, &got);
  for (const char *c = STREAM; *c; c++) TEST_ASSERT_EQUAL(SseReader::READING, reader.feed(*c));
  check(got);
}

// Wrap `body` in chunks of `size` bytes, as a proxy would.
static std::string chunked(const std::string &body, size_t size, bool extension) {
  std::string out;
  for (size_t at = 0; at < body.size(); at += size) {
    const std::string piece = body.substr(at, size);
    char head[32];
    snprintf(head, sizeof(head), "%zX%s\r\n", piece.size(), extension ? ";x=1" : "");
    out += head;
    out += piece;
    out += "\r\n";
  }
  return out;
}

static void test_events_of_a_chunked_body_whatever_the_chunk_size() {
  const size_t sizes[] = {1, 2, 3, 7, 16, 100, 4096};
  for (size_t size : sizes) {
    Got got;
    SseReader reader;
    reader.begin(true, collect, &got);
    const std::string body = chunked(STREAM, size, size == 7);
    for (char c : body) TEST_ASSERT_EQUAL(SseReader::READING, reader.feed(c));
    check(got);
  }
}

static void test_a_zero_chunk_ends_the_stream() {
  Got got;
  SseReader reader;
  reader.begin(true, collect, &got);
  const std::string body = chunked("event: hello\ndata: x\n\n", 5, false) + "0\r\n\r\n";
  SseReader::Result last = SseReader::READING;
  for (char c : body) {
    last = reader.feed(c);
    if (last != SseReader::READING) break;
  }
  TEST_ASSERT_EQUAL(SseReader::ENDED, last);
  TEST_ASSERT_EQUAL(1, got.events.size());
}

static void test_a_line_longer_than_any_frame_is_refused() {
  Got got;
  SseReader reader;
  reader.begin(false, collect, &got);
  reader.feed('d');
  SseReader::Result r = SseReader::READING;
  for (size_t i = 0; i < SseReader::MAX_LINE + 10 && r == SseReader::READING; i++) r = reader.feed('x');
  TEST_ASSERT_EQUAL(SseReader::TOO_LONG, r);
}

// 200 data lines of 10 kB without the blank line that ends an event (2 MB):
// each line is short enough, but the event is not.
static void test_an_event_longer_than_any_frame_is_refused() {
  Got got;
  SseReader reader;
  reader.begin(false, collect, &got);
  const std::string line = "data: " + std::string(10000, 'x') + "\n";
  SseReader::Result r = SseReader::READING;
  size_t fed = 0;
  for (int k = 0; k < 200 && r == SseReader::READING; k++) {
    for (char c : line) {
      r = reader.feed(c);
      fed++;
      if (r != SseReader::READING) break;
    }
  }
  TEST_ASSERT_EQUAL(SseReader::TOO_LONG, r);
  TEST_ASSERT_LESS_THAN(3 * line.size(), fed);  // refused at the second line, not after 2 MB
  TEST_ASSERT_EQUAL(0, got.events.size());
}

static void test_an_event_of_exactly_a_frame_in_several_lines_comes_through() {
  Got got;
  SseReader reader;
  reader.begin(false, collect, &got);
  // Two lines joined by the newline between them: MAX_EVENT bytes in all.
  const std::string a((SseReader::MAX_EVENT - 1) / 2, 'a');
  const std::string b(SseReader::MAX_EVENT - 1 - a.size(), 'b');
  const std::string body = "event: frame\ndata: " + a + "\ndata: " + b + "\n\n";
  for (char c : body) TEST_ASSERT_EQUAL(SseReader::READING, reader.feed(c));
  TEST_ASSERT_EQUAL(1, got.data.size());
  TEST_ASSERT_EQUAL(SseReader::MAX_EVENT, got.data[0].size());

  // One byte more is too much.
  reader.begin(false, collect, &got);
  const std::string over = "data: " + a + "\ndata: " + b + "b\n";
  SseReader::Result r = SseReader::READING;
  for (char c : over) {
    r = reader.feed(c);
    if (r != SseReader::READING) break;
  }
  TEST_ASSERT_EQUAL(SseReader::TOO_LONG, r);
}

static void test_a_frame_of_16_kb_comes_through() {
  Got got;
  SseReader reader;
  reader.begin(true, collect, &got);
  const std::string big(16 * 1024, 'x');
  const std::string body = chunked("event: frame\ndata: " + big + "\n\n", 1400, false);
  for (char c : body) reader.feed(c);
  TEST_ASSERT_EQUAL(1, got.data.size());
  TEST_ASSERT_EQUAL(big.size(), got.data[0].size());
}

static void test_the_response_head() {
  HttpHead head;
  head.reset();
  const char *text =
      "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTRANSFER-ENCODING: Chunked\r\n"
      "Cache-Control: no-cache, no-transform\r\n\r\nrest";
  bool done = false;
  const char *c = text;
  for (; *c && !done; c++) done = head.feed(*c);
  TEST_ASSERT_TRUE(done);
  TEST_ASSERT_EQUAL_STRING("rest", c);
  TEST_ASSERT_EQUAL(200, head.status());
  TEST_ASSERT_TRUE(head.chunked());

  head.reset();
  for (const char *p = "HTTP/1.1 429 Too Many Requests\r\nRetry-After: 60\r\n\r\n"; *p; p++) head.feed(*p);
  TEST_ASSERT_EQUAL(429, head.status());
  TEST_ASSERT_EQUAL(60, head.retryAfterS());
  TEST_ASSERT_FALSE(head.chunked());

  head.reset();
  for (const char *p = "HTTP/1.0 401 Unauthorized\n\n"; *p; p++) head.feed(*p);
  TEST_ASSERT_EQUAL(401, head.status());
}

static StreamAnswer answerTo(const char *text) {
  HttpHead head;
  head.reset();
  for (const char *p = text; *p; p++) head.feed(*p);
  return streamAnswer(head);
}

static void test_what_each_answer_asks_of_the_device() {
  TEST_ASSERT_EQUAL(ANSWER_OPEN, answerTo("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_REFUSED,
                    answerTo("HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_REFUSED, answerTo("HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_BUSY, answerTo("HTTP/1.1 429 Too Many Requests\r\nRetry-After: 60\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_RETRY, answerTo("HTTP/1.1 502 Bad Gateway\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_RETRY, answerTo("HTTP/1.1 503 Service Unavailable\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_RETRY, answerTo("garbage\r\n\r\n"));
}

// The server says no controller belongs to the token: that is its own JSON
// answer, and it refuses the token as a 401 does.
static void test_a_404_from_the_server_refuses_the_token() {
  TEST_ASSERT_EQUAL(ANSWER_REFUSED,
                    answerTo("HTTP/1.1 404 Not Found\r\nContent-Type: application/json; charset=utf-8\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_REFUSED, answerTo("HTTP/1.1 404 Not Found\r\ncontent-type:APPLICATION/JSON\r\n\r\n"));
}

// A proxy in front of the server answers 404 while the server restarts (it has
// no route to it for those seconds). The device must come back as soon as the
// server does, not wait as if its token were refused.
static void test_a_404_from_a_proxy_while_the_server_restarts_is_retried() {
  TEST_ASSERT_EQUAL(ANSWER_RETRY,
                    answerTo("HTTP/1.1 404 Not Found\r\nContent-Type: text/plain; charset=utf-8\r\n"
                             "Content-Length: 19\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_RETRY, answerTo("HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\n\r\n"));
  TEST_ASSERT_EQUAL(ANSWER_RETRY, answerTo("HTTP/1.1 404 Not Found\r\n\r\n"));
}

// A reused head forgets the type of the last answer.
static void test_a_reset_head_forgets_the_content_type() {
  HttpHead head;
  head.reset();
  for (const char *p = "HTTP/1.1 404 Not Found\r\nContent-Type: application/json\r\n\r\n"; *p; p++) head.feed(*p);
  TEST_ASSERT_TRUE(head.json());
  head.reset();
  for (const char *p = "HTTP/1.1 404 Not Found\r\n\r\n"; *p; p++) head.feed(*p);
  TEST_ASSERT_FALSE(head.json());
  TEST_ASSERT_EQUAL(ANSWER_RETRY, streamAnswer(head));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_events_of_a_plain_body);
  RUN_TEST(test_events_of_a_chunked_body_whatever_the_chunk_size);
  RUN_TEST(test_a_zero_chunk_ends_the_stream);
  RUN_TEST(test_a_line_longer_than_any_frame_is_refused);
  RUN_TEST(test_an_event_longer_than_any_frame_is_refused);
  RUN_TEST(test_an_event_of_exactly_a_frame_in_several_lines_comes_through);
  RUN_TEST(test_a_frame_of_16_kb_comes_through);
  RUN_TEST(test_the_response_head);
  RUN_TEST(test_what_each_answer_asks_of_the_device);
  RUN_TEST(test_a_404_from_the_server_refuses_the_token);
  RUN_TEST(test_a_404_from_a_proxy_while_the_server_restarts_is_retried);
  RUN_TEST(test_a_reset_head_forgets_the_content_type);
  return UNITY_END();
}
