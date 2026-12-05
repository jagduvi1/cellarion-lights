// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Which requests the device's page answers.
//
// Host: the page answers only to its own names: an IPv4 address, the
// device's name ("cellarion-lights-1a2b"), and that name under a domain that
// exists only on a home network (homeSuffix() in settings.h: .local, .lan,
// .home, .home.arpa, .internal, .localdomain). A web site that points a name
// of its own at the device (DNS rebinding) sends that name and is turned
// away: a name on the internet cannot end in those.
//
// Origin: a browser says on every POST which page sent it. A POST from
// another page (another web site making the browser post to the device, for
// example to use up the wrong-password tries) is turned away; a POST without
// an Origin (curl, an old browser) is judged by the session and form token
// alone.
#pragma once

#include <stddef.h>

namespace lc {

// `hostHeader` as the browser sent it ("10.0.0.5", "name.local:80").
bool pageHostAllowed(const char *hostHeader, const char *deviceName);

// `origin` is the Origin header ("" when there was none).
bool originAllowed(const char *origin, const char *hostHeader);

}  // namespace lc
