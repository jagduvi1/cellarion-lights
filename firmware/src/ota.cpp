// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ota.h"

#include <Arduino.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>

#include "log.h"
#include "textutil.h"
#include "version.h"

// The core keeps a new image without asking unless this says it will decide
// later (cores/esp32/esp32-hal-misc.c, initArduino).
extern "C" bool verifyRollbackLater() { return true; }

namespace ota {

static const uint32_t KEEP_AFTER_MS = 30000;
static const uint32_t GIVE_UP_MS = 3UL * 60 * 1000;
static const uint32_t STALLED_MS = 20000;

static bool trial = false;
static bool cameBack = false;
static uint32_t reachableSince = 0;

static volatile bool active = false;
static volatile uint32_t movedAt = 0;
static bool failed = false;
static size_t received = 0;
static char error[120] = "";
static lc::StreamSearch mark(FIRMWARE_MARK);
static esp_timer_handle_t guard = nullptr;

static void guardTick(void *) {
  if (active && millis() - movedAt > STALLED_MS) esp_restart();
}

void begin() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  trial = esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  cameBack = esp_ota_get_last_invalid_partition() != nullptr;
  if (trial) LOG("[update] new firmware on trial: kept once its page has been reachable for 30 s");
  if (cameBack) LOG("[update] an earlier update did not start; this is the firmware that came back");

  const esp_timer_create_args_t args = {guardTick, nullptr, ESP_TIMER_TASK, "upload-guard"};
  if (esp_timer_create(&args, &guard) == ESP_OK) esp_timer_start_periodic(guard, 1000000);
}

void loop(bool pageReachable) {
  if (!trial) return;
  const uint32_t now = millis();
  if (pageReachable) {
    if (!reachableSince) reachableSince = now ? now : 1;
    if (now - reachableSince >= KEEP_AFTER_MS) {
      esp_ota_mark_app_valid_cancel_rollback();
      trial = false;
      LOG("[update] the new firmware is kept");
      return;
    }
  } else {
    reachableSince = 0;
  }
  if (now > GIVE_UP_MS) {
    LOG("[update] the new firmware did not get its page up; going back to the old one");
    delay(100);
    esp_ota_mark_app_invalid_rollback_and_reboot();
    trial = false;  // only reached when there is no old firmware to go back to
    LOG("[update] there is no old firmware to go back to; keeping this one");
  }
}

bool onTrial() { return trial; }
bool rolledBack() { return cameBack; }

static void fail(const char *why) {
  if (!failed) {
    failed = true;
    strncpy(error, why, sizeof(error) - 1);
    error[sizeof(error) - 1] = '\0';
    LOG("[update] %s", why);
  }
  if (Update.isRunning()) Update.abort();
}

void uploadStart() {
  failed = false;
  error[0] = '\0';
  received = 0;
  mark.reset();
  movedAt = millis();
  active = true;
  LOG("[update] upload started");
  if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) fail(Update.errorString());
}

void uploadWrite(const uint8_t *data, size_t length) {
  movedAt = millis();
  esp_task_wdt_reset();  // a long upload is one long call of the loop
  if (failed || !length) return;
  if (received == 0 && data[0] != 0xE9) {
    fail("This is not an app file. Upload cellarion-lights-…-app.bin; the -full.bin is for a first install over USB.");
    return;
  }
  mark.feed(data, length);
  if (Update.write(const_cast<uint8_t *>(data), length) != length) fail(Update.errorString());
  received += length;
}

bool uploadEnd() {
  active = false;
  if (failed) return false;
  if (!mark.found()) {
    fail("This file is not a Cellarion lights firmware; nothing was changed.");
    return false;
  }
  if (!Update.end(true)) {
    fail(Update.errorString());
    return false;
  }
  LOG("[update] %u bytes written and checked", (unsigned)received);
  return true;
}

void uploadAborted() {
  active = false;
  fail("The upload broke off; nothing was changed.");
}

bool uploading() { return active; }
const char *uploadError() { return error; }

}  // namespace ota
