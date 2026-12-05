// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Updating safely.
//
// Uploads. A firmware file uploaded on the page is written to the spare app
// slot while the running one stays as it is. It is only started when the
// whole file arrived, is an image for this chip, passes the image check, and
// holds FIRMWARE_MARK (a check against uploading the wrong file, not a
// signature: images are not signed). A failed or broken upload restarts the
// device on the firmware it had. The web server gives up on an upload after
// 15 seconds without a byte (lib/WebServer); as a second guard, one that
// stops moving for 20 seconds restarts the device from a timer outside the
// loop.
//
// Rollback. The bootloader of the Arduino core is built with app rollback
// (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE), so a new image starts "on trial".
// This firmware takes over the decision from the core (verifyRollbackLater):
// a new image is kept once its page has been reachable for 30 seconds, on
// the home network or on the set-up network. If that has not happened 3
// minutes after it started, or it restarts before, the old firmware comes
// back. Not reaching Cellarion is no reason to go back: the server may be
// down. While on trial an upload is refused (web.cpp): it would be written
// over the firmware this one goes back to.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ota {

void begin();
void loop(bool pageReachable);

bool onTrial();     // this image is new and not yet kept
bool rolledBack();  // an update did not start, and this firmware came back

void uploadStart();
void uploadWrite(const uint8_t *data, size_t length);
bool uploadEnd();  // true: written and checked; restart to run it
void uploadAborted();
bool uploading();
const char *uploadError();

}  // namespace ota
