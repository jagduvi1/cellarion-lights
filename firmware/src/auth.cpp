// SPDX-License-Identifier: AGPL-3.0-or-later
#include "auth.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_timer.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include "log.h"
#include "store.h"
#include "textutil.h"
#include "throttle.h"

namespace auth {

static const uint32_t ROUNDS = 10000;
static const uint32_t IDLE_MS = 2UL * 3600 * 1000;
static const uint32_t LIFE_MS = 24UL * 3600 * 1000;
static const uint8_t MAX_SESSIONS = 4;

static store::Password saved;
static bool have = false;
static lc::Throttle throttle;
static lc::Claim claim;
static Session sessions[MAX_SESSIONS];

// The wrong-password count, in RTC memory: a restart (a crash, the watchdog,
// "Start again", an update) leaves it as it was, so making the device restart
// never opens signing in early. Only a loss of power clears it; the magic and
// the check byte tell a count from what the memory holds after power-up.
struct Kept {
  uint32_t magic;
  uint8_t failures;
  uint8_t check;
};
static const uint32_t KEPT_MAGIC = 0x434C5448;
static RTC_NOINIT_ATTR Kept kept;

static void keep() {
  kept.failures = throttle.failures();
  kept.check = (uint8_t)~kept.failures;
  kept.magic = KEPT_MAGIC;
}

static uint64_t uptimeMs() { return (uint64_t)esp_timer_get_time() / 1000; }

static bool derive(const char *password, const uint8_t *salt, uint32_t rounds, uint8_t out[32]) {
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  bool ok = mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
            mbedtls_pkcs5_pbkdf2_hmac(&ctx, (const unsigned char *)password, strlen(password), salt, 16, rounds, 32,
                                      out) == 0;
  mbedtls_md_free(&ctx);
  return ok;
}

static void randomHex(char out[33]) {
  uint8_t bytes[16];
  esp_fill_random(bytes, sizeof(bytes));
  lc::hexEncode(bytes, sizeof(bytes), out);
}

static void endAll() {
  for (Session &s : sessions) s.used = false;
}

void begin() {
  have = store::loadPassword(saved);
  if (kept.magic == KEPT_MAGIC && kept.check == (uint8_t)~kept.failures && kept.failures) {
    throttle.restore(kept.failures, millis());
    const uint32_t waitS = throttle.waitS(millis());
    if (waitS) LOG("[page] %u wrong passwords before the restart: signing in opens in %lu s", kept.failures,
                   (unsigned long)waitS);
  }
  keep();
}

bool hasPassword() { return have; }

void bootPressed() {
  throttle.succeeded();
  keep();
  if (!have) claim.pressed(uptimeMs());
}

lc::Claim::State claimState() { return claim.state(uptimeMs()); }
uint32_t claimSecondsLeft() { return claim.secondsLeft(uptimeMs()); }

bool setPassword(const char *password) {
  const size_t n = strlen(password);
  if (n < MIN_PASSWORD || n > MAX_PASSWORD) return false;
  store::Password p;
  esp_fill_random(p.salt, sizeof(p.salt));
  p.iterations = ROUNDS;
  if (!derive(password, p.salt, p.iterations, p.hash)) return false;
  store::savePassword(p);
  saved = p;
  have = true;
  endAll();
  throttle.succeeded();
  keep();
  claim.used();
  return true;
}

Check check(const char *password, uint32_t &waitS) {
  const uint32_t now = millis();
  waitS = throttle.waitS(now);
  if (waitS) return CHECK_WAIT;
  uint8_t hash[32];
  if (!have || strlen(password) > MAX_PASSWORD || !derive(password, saved.salt, saved.iterations, hash) ||
      !lc::sameBytes(hash, saved.hash, sizeof(hash))) {
    throttle.failed(now);
    keep();
    waitS = throttle.waitS(now);
    return CHECK_WRONG;
  }
  throttle.succeeded();
  keep();
  return CHECK_OK;
}

void forget() {
  store::clearPassword();
  have = false;
  endAll();
  throttle.succeeded();
  keep();
}

static bool expired(const Session &s, uint32_t now) {
  return !s.used || now - s.usedAt > IDLE_MS || now - s.createdAt > LIFE_MS;
}

const Session *start() {
  const uint32_t now = millis();
  Session *slot = nullptr;
  for (Session &s : sessions) {
    if (expired(s, now)) {
      slot = &s;
      break;
    }
    if (!slot || s.usedAt < slot->usedAt) slot = &s;  // else the one used longest ago makes room
  }
  slot->used = true;
  randomHex(slot->id);
  randomHex(slot->csrf);
  slot->createdAt = now;
  slot->usedAt = now;
  return slot;
}

const Session *find(const char *cookieHeader) {
  if (!cookieHeader) return nullptr;
  const char *at = strstr(cookieHeader, "cl_sid=");
  if (!at) return nullptr;
  at += 7;
  char id[33];
  size_t n = 0;
  while (n < 32 && isxdigit((unsigned char)at[n])) {
    id[n] = at[n];
    n++;
  }
  id[n] = '\0';
  if (n != 32) return nullptr;
  const uint32_t now = millis();
  for (Session &s : sessions) {
    if (expired(s, now)) {
      s.used = false;
      continue;
    }
    if (lc::sameText(s.id, id)) {
      s.usedAt = now;
      return &s;
    }
  }
  return nullptr;
}

void end(const char *id) {
  for (Session &s : sessions)
    if (s.used && lc::sameText(s.id, id)) s.used = false;
}

}  // namespace auth
