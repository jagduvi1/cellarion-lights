// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The firmware's name and version. tools/version.py reads FIRMWARE_VERSION
// from here, and a release tag must match it (v1.0.0 for "1.0.0").
#pragma once

#define FIRMWARE_NAME "Cellarion lights"
#define FIRMWARE_VERSION "1.0.1"
// What the device calls itself in its status report.
#define FIRMWARE_ID "cellarion-lights " FIRMWARE_VERSION

// Every image of this firmware holds this text; an upload without it is not
// started (ota.cpp), so a file for another project cannot lock the owner out
// of the page.
#define FIRMWARE_MARK "CellarionLightsFirmware/1"
