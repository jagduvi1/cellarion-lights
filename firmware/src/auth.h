// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The page password and who is signed in.
//
// The first password can only be chosen by someone with the board in hand: a
// press of the BOOT button within 15 minutes of the device starting opens the
// form for 10 minutes (lc::Claim, claim.h). After that it is kept only as a
// salted PBKDF2-HMAC-SHA256 hash (10,000 rounds, mbedtls). Signing in gives a
// session cookie (HttpOnly, SameSite=Strict) and a token every form sends
// back, so another web page cannot make the browser change a setting. At
// most four sessions; one ends after 2 hours without use or 24 hours in all,
// and all end when the device restarts or the password changes. Wrong
// passwords are throttled (throttle.h); the count outlives a restart, and a
// BOOT press clears it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "claim.h"

namespace auth {

const size_t MIN_PASSWORD = 8;
const size_t MAX_PASSWORD = 64;

void begin();
bool hasPassword();

// Set (or change) the password and end every session. False when the
// length is outside MIN_PASSWORD..MAX_PASSWORD.
bool setPassword(const char *password);

enum Check { CHECK_OK, CHECK_WRONG, CHECK_WAIT };
// CHECK_WAIT: too many wrong tries; `waitS` says how long.
Check check(const char *password, uint32_t &waitS);

void forget();  // the password and every session

// A short press of the BOOT button: opens signing in again after wrong
// passwords, and lets the first password be chosen.
void bootPressed();
// Whether the first password may be chosen now, and for how long.
lc::Claim::State claimState();
uint32_t claimSecondsLeft();

struct Session {
  bool used;
  char id[33];
  char csrf[33];
  uint32_t createdAt;
  uint32_t usedAt;
};

// A new session; its id goes in the cookie.
const Session *start();
// The session the Cookie header names, or nullptr. Counts as use.
const Session *find(const char *cookieHeader);
void end(const char *id);

}  // namespace auth
