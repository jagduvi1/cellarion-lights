// SPDX-License-Identifier: AGPL-3.0-or-later
//
// https for the firmware: the Mozilla root list built into the image, and the
// set-up every TLS client of the firmware shares.
//
// The list is data/cert/x509_crt_bundle.bin, made by tools/gen_crt_bundle.py
// from Mozilla's PEM list and embedded by platformio.ini (embed_files). Only
// a server whose certificate chains to one of those roots and names the host
// is accepted; there is no "accept anything" switch, because the connection
// carries the controller's token. The dates of the certificates are checked
// here too, once the device knows the time (certdates.h).
#pragma once

#include <WiFiClientSecure.h>

// "https://…" → true. Anything else is plain http.
bool isHttps(const char *url);

// Give a TLS client the root list and a handshake time limit.
void prepareTls(WiFiClientSecure &client);

enum CertDates { CERT_DATES_OK, CERT_DATES_BAD, CERT_DATES_UNCHECKED };
// The certificates the server sent on this open connection, against the
// clock: BAD when one has expired or is not valid yet, UNCHECKED while the
// time is not known.
CertDates checkCertificateDates(WiFiClientSecure &client);

#define CERT_DATES_BAD_TEXT "The server's certificate has expired or is not valid yet"
