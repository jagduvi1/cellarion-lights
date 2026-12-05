// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The HTML of the device's page. Plain, readable English, no external fonts
// or scripts, and every value that came from outside (network names, the
// server address, errors) escaped.
#pragma once

#include <WebServer.h>

#include "auth.h"

namespace page {

// Starts a 200 text/html answer sent in chunks, with the headers every page
// carries.
class Out {
 public:
  explicit Out(WebServer &server, int status = 200);
  ~Out();
  Out &operator<<(const char *raw);
  Out &operator<<(long number);
  Out &text(const char *untrusted);  // escaped
  void flush();

 private:
  WebServer &server_;
  char buf_[1024];
  size_t n_ = 0;
};

void commonHeaders(WebServer &server);

// The first visit: press BOOT, then choose the password (auth.h). The page
// asks /claim every few seconds and opens the form once BOOT was pressed.
// `nonce` goes back with the form: another web site cannot read this page, so
// it cannot post the form blind. `closed`: the time for the first password
// has passed; the device must be started again.
void choosePassword(WebServer &server, const char *problem, const char *nonce, bool closed);
void signIn(WebServer &server, const char *problem);
void home(WebServer &server, const auth::Session &session, const char *message, bool problem);
void joining(WebServer &server, const auth::Session &session, const char *ssid);
void notice(WebServer &server, const char *title, const char *text, int reloadAfterS);

}  // namespace page
