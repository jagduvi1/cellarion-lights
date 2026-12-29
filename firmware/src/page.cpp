// SPDX-License-Identifier: AGPL-3.0-or-later
#include "page.h"

#include <Arduino.h>

#include "app.h"
#include "color.h"
#include "lights.h"
#include "net.h"
#include "ota.h"
#include "settings.h"
#include "stream.h"
#include "version.h"

namespace page {

// ---- Output -----------------------------------------------------------------

void commonHeaders(WebServer &server) {
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("X-Frame-Options", "DENY");
  server.sendHeader("X-Content-Type-Options", "nosniff");
  // same-origin, not no-referrer: under no-referrer a browser sends
  // "Origin: null" on the page's own form posts and fetches, and
  // lc::originAllowed rightly refuses null. Other sites still get no referrer.
  server.sendHeader("Referrer-Policy", "same-origin");
  server.sendHeader("Content-Security-Policy",
                    "default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                    "frame-ancestors 'none'; form-action 'self'; base-uri 'none'");
}

Out::Out(WebServer &server, int status) : server_(server) {
  commonHeaders(server);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(status, "text/html; charset=utf-8", "");
}

Out::~Out() {
  flush();
  server_.sendContent("");
}

void Out::flush() {
  if (n_) server_.sendContent(buf_, n_);
  n_ = 0;
}

Out &Out::operator<<(const char *raw) {
  while (*raw) {
    if (n_ == sizeof(buf_)) flush();
    buf_[n_++] = *raw++;
  }
  return *this;
}

Out &Out::operator<<(long number) {
  char t[16];
  snprintf(t, sizeof(t), "%ld", number);
  return *this << t;
}

Out &Out::text(const char *s) {
  for (; s && *s; s++) {
    switch (*s) {
      case '&': *this << "&amp;"; break;
      case '<': *this << "&lt;"; break;
      case '>': *this << "&gt;"; break;
      case '"': *this << "&quot;"; break;
      case '\'': *this << "&#39;"; break;
      default: {
        const char one[2] = {*s, '\0'};
        *this << one;
      }
    }
  }
  return *this;
}

// ---- Pieces -------------------------------------------------------------------

static const char STYLE[] =
    "<style>"
    ":root{--bg:#faf8f6;--fg:#222;--mut:#666;--line:#ddd;--card:#fff;--acc:#7a1f3d;--warn:#8a5a00;--bad:#b00020;--ok:#1f6b3a}"
    "@media(prefers-color-scheme:dark){:root{--bg:#141212;--fg:#eee;--mut:#aaa;--line:#3a3434;--card:#1e1b1b;"
    "--acc:#e58aa6;--warn:#e6b450;--bad:#ff7086;--ok:#7bd69a}}"
    "*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);"
    "font:16px/1.45 system-ui,-apple-system,'Segoe UI',Roboto,sans-serif}"
    "main{max-width:46rem;margin:0 auto;padding:1rem}h1{font-size:1.45rem;margin:.4rem 0 0}"
    "h2{font-size:1.15rem;margin:0 0 .5rem}h3{font-size:1rem;margin:1.1rem 0 .3rem}"
    ".sub,.note{color:var(--mut);font-size:.92rem}"
    "section{background:var(--card);border:1px solid var(--line);border-radius:8px;padding:1rem;margin:1rem 0;overflow-x:auto}"
    "label{display:block;margin:.7rem 0 .2rem;font-weight:600}label.inline{display:inline;font-weight:400;margin:0}"
    "input,select,button{font:inherit;padding:.45rem .6rem;border:1px solid var(--line);border-radius:6px;"
    "background:var(--bg);color:var(--fg);max-width:100%}"
    "input[type=text],input[type=password]{width:100%}input[type=number]{width:6.5rem}"
    "button{background:var(--acc);border-color:var(--acc);color:#fff;cursor:pointer;margin:.4rem .3rem 0 0}"
    "button.plain{background:transparent;color:var(--acc)}"
    ".msg{padding:.6rem .8rem;border-radius:6px;border:2px solid var(--ok)}.msg.bad{border-color:var(--bad)}"
    ".warn{color:var(--warn)}.bad{color:var(--bad)}"
    "dl{display:grid;grid-template-columns:max-content 1fr;gap:.25rem 1rem;margin:0}dt{color:var(--mut)}dd{margin:0}"
    "table{border-collapse:collapse}td,th{padding:.25rem .4rem .25rem 0;text-align:left;vertical-align:middle}"
    ".row{display:flex;flex-wrap:wrap;gap:.4rem;align-items:center}"
    "</style>";

static void head(Out &o, const auth::Session *session) {
  o << "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Cellarion lights</title>";
  if (session) o << "<meta name=\"csrf\" content=\"" << session->csrf << "\">";
  o << STYLE << "</head><body><main><h1>Cellarion lights</h1><p class=\"sub\">";
  o.text(app::deviceName) << " &middot; firmware " FIRMWARE_VERSION "</p>";
}

static void foot(Out &o) { o << "</main></body></html>"; }

static void csrf(Out &o, const auth::Session &s) {
  o << "<input type=\"hidden\" name=\"csrf\" value=\"" << s.csrf << "\">";
}

static void message(Out &o, const char *text, bool problem) {
  if (!text || !*text) return;
  o << "<p class=\"msg" << (problem ? " bad" : "") << "\" role=\"status\">";
  o.text(text) << "</p>";
}

static void duration(Out &o, uint32_t seconds) {
  if (seconds < 90) o << (long)seconds << " s";
  else if (seconds < 90 * 60) o << (long)(seconds / 60) << " min";
  else if (seconds < 48 * 3600) o << (long)(seconds / 3600) << " h " << (long)(seconds / 60 % 60) << " min";
  else o << (long)(seconds / 86400) << " days";
}

static const char *signalWord(int rssi) {
  if (rssi >= -60) return "good";
  if (rssi >= -70) return "fair";
  if (rssi >= -80) return "weak";
  return "very weak: move the board closer to the router, not behind the bottles";
}

// ---- First visit and sign-in ----------------------------------------------------

void choosePassword(WebServer &server, const char *problem, const char *nonce, bool closed) {
  Out o(server, problem ? 400 : 200);
  head(o, nullptr);
  message(o, problem, true);
  o << "<section><h2>Choose a password for this page</h2>"
       "<p>This page holds the device's settings: its Wi-Fi, the server, its token and its strips. "
       "Anyone on your network could open it, so it needs a password before anything else. "
       "You need it each time you open this page.</p>";
  if (closed) {
    o << "<p class=\"msg bad\">The time to choose the first password has passed: it is open for 15 minutes "
         "after the device starts. Start the device again (unplug it and plug it in, or press its EN or RST "
         "button), open this page, and press BOOT within 15 minutes.</p></section>";
    foot(o);
    return;
  }
  o << "<p id=\"claim\" role=\"status\"><b>First, press the BOOT button on the board once</b> (the small button "
       "marked BOOT or IO0, next to the USB socket). That shows the device it is you, with the board in hand, "
       "who chooses the password. Waiting for the press&hellip;</p>"
       "<form id=\"cf\" method=\"post\" action=\"/setup\"><input type=\"hidden\" name=\"nonce\" value=\""
    << nonce
    << "\"><label for=\"p1\">Password (8 to 64 characters)</label>"
       "<input id=\"p1\" type=\"password\" name=\"password\" minlength=\"8\" maxlength=\"64\" "
       "autocomplete=\"new-password\" required>"
       "<label for=\"p2\">The same password again</label>"
       "<input id=\"p2\" type=\"password\" name=\"again\" minlength=\"8\" maxlength=\"64\" "
       "autocomplete=\"new-password\" required>"
       "<button id=\"cb\">Save the password</button></form>"
       "<p class=\"note\">Forgot it later? Hold the board's BOOT button for 5 seconds while the device runs; "
       "that clears the password and the token.</p></section>"
       "<script>const $=i=>document.getElementById(i),b=$('cb');b.disabled=true;"
       "function poll(){fetch('/claim').then(r=>r.json()).then(j=>{"
       "if(j.state=='closed'||j.state=='done'){location.reload();return}"
       "const open=j.state=='open';b.disabled=!open;"
       "if(open)$('claim').textContent='BOOT was pressed. Choose the password now (within '"
       "+Math.ceil(j.leftS/60)+' minutes).';"
       "setTimeout(poll,open?15000:1500)}).catch(()=>setTimeout(poll,3000))}poll()</script>";
  foot(o);
}

void signIn(WebServer &server, const char *problem) {
  Out o(server, problem ? 401 : 200);
  head(o, nullptr);
  message(o, problem, true);
  o << "<section><h2>Sign in</h2><form method=\"post\" action=\"/login\">"
       "<label for=\"p\">Password</label>"
       "<input id=\"p\" type=\"password\" name=\"password\" maxlength=\"64\" autocomplete=\"current-password\" "
       "required autofocus><button>Sign in</button></form>"
       "<p class=\"note\">Too many wrong passwords close signing in for a while; a press of the board's BOOT "
       "button opens it again.</p>"
       "<p class=\"note\">Forgot the password? Hold the board's BOOT button for 5 seconds while the device runs, "
       "until the first LED blinks orange, then let go. That clears the password and the token "
       "(Wi-Fi, server and strips stay); choose a new password here and paste a new token from Cellarion.</p>"
       "</section>";
  foot(o);
}

void notice(WebServer &server, const char *title, const char *text, int reloadAfterS) {
  Out o(server);
  head(o, nullptr);
  o << "<section><h2>";
  o.text(title) << "</h2><p>";
  o.text(text) << "</p></section>";
  if (reloadAfterS > 0) o << "<script>setTimeout(()=>location.href='/'," << (long)reloadAfterS * 1000 << ")</script>";
  foot(o);
}

// ---- The settings page ------------------------------------------------------------

static void nowSection(Out &o) {
  o << "<section><h2>Now</h2><dl>";
  o << "<dt>Wi-Fi</dt><dd>";
  if (net::online()) {
    const int rssi = net::rssi();
    o << "&ldquo;";
    o.text(net::savedSsid()) << "&rdquo;, signal " << (long)rssi << " dBm (" << signalWord(rssi) << ")";
  } else if (net::portalOpen()) {
    o << "Not on your Wi-Fi: the set-up network &ldquo;cellarion-lights&rdquo; is open";
  } else {
    o << "Joining&hellip;";
  }
  o << "</dd>";
  if (net::online()) {
    const String ip = net::ip().toString();
    o << "<dt>Address</dt><dd>http://" << ip.c_str() << "/ &middot; http://";
    o.text(app::deviceName) << ".local/</dd>";
  }

  o << "<dt>Cellarion</dt><dd>";
  const lc::Settings &s = app::settings;
  switch (stream::state()) {
    case lc::STREAM_UP:
      o << "Connected for ";
      duration(o, (millis() - stream::upSinceMs()) / 1000);
      if (stream::reconnects()) {
        o << " <span class=\"note\">(" << (long)stream::reconnects() << " reconnects since start; the last because: ";
        o.text(stream::lastProblem()) << ")</span>";
      }
      break;
    case lc::STREAM_REFUSED:
      o << "<span class=\"bad\">The server refused the token.</span> Add the controller again in Cellarion "
           "(or check it is still there) and paste its new token below. <span class=\"note\">";
      o.text(stream::lastError()) << "</span>";
      break;
    case lc::STREAM_IDLE:
      o << (s.server[0] && s.token[0] ? "Not connected" : "No server address or token saved yet");
      break;
    case lc::STREAM_CONNECTING:
      if (!stream::lastError()[0]) {
        o << "Connecting&hellip;";
        break;
      }
      // fall through: connecting again after a problem
    default:
      o << "Not connected";
      if (stream::lastError()[0]) {
        o << ": ";
        o.text(stream::lastError());
      }
      o << ". Trying again.";
  }
  o << "</dd>";

  const lights::Stats st = lights::stats();
  o << "<dt>Lights</dt><dd>";
  if (!st.on) {
    o << "Dark";
  } else {
    o << (long)st.lit << " LEDs lit, about " << (long)(st.estMa + 0.5f) << " mA of " << (long)lc::budgetMa(s)
      << " mA, for ";
    duration(o, st.secondsLeft);
    o << " more";
    if (st.upperScale < 0.999f) {
      o << " <span class=\"warn\">(all dimmed to " << (long)(st.upperScale * 100 + 0.5f) << " % to fit the budget)</span>";
    } else if (st.lowerScale < 0.999f) {
      o << " <span class=\"note\">(the layers under the top one dimmed to " << (long)(st.lowerScale * 100 + 0.5f)
        << " % to fit the budget)</span>";
    }
  }
  o << "</dd>";

  o << "<dt>Firmware</dt><dd>" FIRMWARE_VERSION;
  if (ota::onTrial()) o << " <span class=\"warn\">(new: kept once this page has been up for 30 s)</span>";
  if (ota::rolledBack()) o << " <span class=\"warn\">(an update did not start, so this firmware came back)</span>";
  o << "</dd><dt>Running for</dt><dd>";
  duration(o, millis() / 1000);
  o << " &middot; free memory " << (long)(ESP.getFreeHeap() / 1024) << " kB (lowest "
    << (long)(ESP.getMinFreeHeap() / 1024) << " kB)</dd></dl></section>";
}

static void serverSection(Out &o, const auth::Session &session) {
  const lc::Settings &s = app::settings;
  o << "<section id=\"server\"><h2>Cellarion</h2><form method=\"post\" action=\"/server\">";
  csrf(o, session);
  o << "<label for=\"srv\">Server address</label>"
       "<input id=\"srv\" type=\"text\" name=\"server\" maxlength=\"127\" autocomplete=\"off\" spellcheck=\"false\" "
       "placeholder=\"https://cellarion.app\" value=\"";
  o.text(s.server) << "\"><p class=\"note\">https://cellarion.app, or the address of your own Cellarion.</p>";
  lc::ServerUrl u;
  if (lc::parseServerUrl(s.server, u) && !u.https) {
    o << "<p class=\"warn\">Plain http: the token travels unencrypted. That is fine for a server in your own home; "
         "the device refuses plain http to an address on the internet.</p>";
  }
  o << "<label for=\"tok\">Token</label>"
       "<input id=\"tok\" type=\"password\" name=\"token\" maxlength=\"95\" autocomplete=\"off\" spellcheck=\"false\" "
       "placeholder=\""
    << (s.token[0] ? "Saved. Leave empty to keep it." : "cel_…") << "\">"
       "<p class=\"note\">In Cellarion: Settings &rarr; Light controllers &rarr; Add controller. Cellarion shows the "
       "token once; paste it here. This page never shows it again. A token is only ever sent to the server it was "
       "saved with: a new server name needs the token again.</p>"
       "<button>Save</button></form></section>";
}

static const char *const ORDERS[][2] = {
    {"GRB", "GRB: most strips (WS2812B, WS2813, WS2815)"},
    {"RGB", "RGB"},
    {"BRG", "BRG"},
    {"RBG", "RBG"},
    {"GBR", "GBR"},
    {"BGR", "BGR"},
    {"GRBW", "GRBW: most strips with a white LED (SK6812)"},
    {"RGBW", "RGBW"},
};

static void orderSelect(Out &o, uint8_t output, const char *current) {
  o << "<select name=\"order" << (long)output << "\">";
  bool found = false;
  for (const auto &entry : ORDERS) {
    const bool sel = strcmp(entry[0], current) == 0;
    found = found || sel;
    o << "<option value=\"" << entry[0] << "\"" << (sel ? " selected" : "") << ">" << entry[1] << "</option>";
  }
  if (!found) {
    o << "<option selected value=\"";
    o.text(current) << "\">";
    o.text(current) << "</option>";
  }
  o << "</select>";
}

static void pinSelect(Out &o, uint8_t output, int current) {
  size_t count;
  const uint8_t *pins = lc::usablePins(count);
  o << "<select name=\"pin" << (long)output << "\">";
  for (size_t i = 0; i < count; i++) {
    o << "<option value=\"" << (long)pins[i] << "\"" << (pins[i] == current ? " selected" : "") << ">GPIO "
      << (long)pins[i] << (lc::pinDiscouraged(pins[i]) ? " (see below)" : "") << "</option>";
  }
  o << "</select>";
}

// A pin for a strip not used yet: a good one that no strip has.
static int freePin(const lc::Settings &s) {
  static const uint8_t GOOD[] = {16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 4, 13, 14, 5};
  for (uint8_t pin : GOOD) {
    if (!lc::pinUsable(pin)) continue;
    bool taken = false;
    for (uint8_t i = 0; i < s.outputCount; i++) taken = taken || s.outputs[i].pin == pin;
    if (!taken) return pin;
  }
  return -1;
}

static void relaySelect(Out &o, uint8_t output, int current) {
  size_t count;
  const uint8_t *pins = lc::usablePins(count);
  o << "<select name=\"relay" << (long)output << "\"><option value=\"\">None</option>";
  for (size_t i = 0; i < count; i++) {
    o << "<option value=\"" << (long)pins[i] << "\"" << (pins[i] == current ? " selected" : "") << ">GPIO "
      << (long)pins[i] << "</option>";
  }
  o << "</select>";
}

static void stripsSection(Out &o, const auth::Session &session) {
  const lc::Settings &s = app::settings;
  const uint8_t rows = s.outputCount < lc::MAX_OUTPUTS ? s.outputCount + 1 : lc::MAX_OUTPUTS;
  o << "<section id=\"strips\"><h2>LED strips</h2><form method=\"post\" action=\"/strips\">";
  csrf(o, session);
  o << "<table><tr><th>Strip</th><th>GPIO of its data wire</th><th>LEDs</th><th>Colour order</th>"
       "<th>GPIO of its power relay</th></tr>";
  for (uint8_t i = 0; i < rows; i++) {
    const bool used = i < s.outputCount;
    const lc::OutputCfg &out = s.outputs[i];
    o << "<tr><td>" << (long)(i + 1) << "</td><td>";
    pinSelect(o, i, used ? out.pin : freePin(s));
    o << "</td><td><input type=\"number\" name=\"leds" << (long)i << "\" min=\"0\" max=\"2048\" inputmode=\"numeric\"";
    if (used) o << " value=\"" << (long)out.leds << "\"";
    else o << " placeholder=\"not used\"";
    o << "></td><td>";
    orderSelect(o, i, used ? out.order : "GRB");
    o << "</td><td>";
    relaySelect(o, i, used ? out.relay : lc::NO_RELAY);
    o << "</td></tr>";
  }
  o << "</table><p class=\"note\">Strip 1 is output 0 in Cellarion, strip 2 output 1, and so on: the numbers are "
       "kept, so a strip cannot be left empty while one after it is used. Leave the LEDs of the last row empty to "
       "not use it. At most 2,048 LEDs on all strips together.</p>"
       "<p class=\"note\">GPIO 16 to 33 are good choices. Avoid GPIO 2, 12 and 15: they decide how the chip starts, "
       "so a strip or a level shifter on them can keep the board from starting (and 2 is the board's own LED on "
       "many boards). 0 is the BOOT button, 1 and 3 the USB serial port, 6 to 11 belong to the flash chip, and "
       "34 to 39 can only read.</p>"
       "<p class=\"note\">A power relay (optional) switches the strip's power: it closes only while the strip has "
       "something to show, and opens two seconds after it goes dark. Strips may share a relay. A relay may use "
       "GPIO 12 when the board has its relay wired there. A separate relay module with a pull-up on GPIO 12 "
       "can keep the board from starting.</p>"
       "<label class=\"inline\"><input type=\"checkbox\" name=\"relayLow\" value=\"1\""
    << (app::settings.relayLow ? " checked" : "")
    << "> The relays close on a low signal</label><br><button>Save the strips</button></form>";

  // The strip finder works on the rows above, saved or not.
  o << "<h3>Find your strip's settings</h3>"
       "<p class=\"note\">These tests light the strip on the GPIO and with the colour order chosen above, saved or "
       "not. Each lasts a minute; then the frame comes back.</p>"
       "<div class=\"row\"><label class=\"inline\" for=\"tOut\">Test strip</label><select id=\"tOut\">";
  for (uint8_t i = 0; i < rows; i++) o << "<option value=\"" << (long)i << "\">" << (long)(i + 1) << "</option>";
  o << "</select></div>"
       "<h3>1. Colour order</h3><button type=\"button\" onclick=\"t('c3')\">Light the first three LEDs</button>"
       "<p>What colour does each of them show?</p><div class=\"row\">";
  for (int i = 0; i < 3; i++) {
    o << "LED " << (long)(i + 1) << " <select id=\"c3" << (long)i << "\"><option value=\"R\">red</option>"
      << "<option value=\"G\"" << (i == 1 ? " selected" : "") << ">green</option><option value=\"B\""
      << (i == 2 ? " selected" : "") << ">blue</option></select>";
  }
  o << "<button type=\"button\" onclick=\"pick(3)\">Use these</button></div>"
       "<p class=\"note\">All three show the same colour? Then the strip has a white LED. "
       "<button type=\"button\" class=\"plain\" onclick=\"t('c4')\">Light the first four LEDs</button> and say what "
       "each of the four shows:</p><div class=\"row\">";
  for (int i = 0; i < 4; i++) {
    o << "LED " << (long)(i + 1) << " <select id=\"c4" << (long)i << "\">";
    static const char *const NAMES[][2] = {{"R", "red"}, {"G", "green"}, {"B", "blue"}, {"W", "white"}};
    for (int k = 0; k < 4; k++)
      o << "<option value=\"" << NAMES[k][0] << "\"" << (k == i ? " selected" : "") << ">" << NAMES[k][1] << "</option>";
    o << "</select>";
  }
  o << "<button type=\"button\" onclick=\"pick(4)\">Use these</button></div>"
       "<button type=\"button\" onclick=\"t('order')\">Check: red, green, blue</button>"
       "<h3>2. Number of LEDs</h3><p class=\"note\">Lights one LED alone; the first is 1. Move it to the last LED "
       "of the strip.</p>"
       "<input id=\"ledR\" type=\"range\" min=\"1\" max=\"600\" value=\"1\" style=\"width:100%\" "
       "onchange=\"step(0,this.value)\" aria-label=\"LED number\"><div class=\"row\">"
       "<button type=\"button\" class=\"plain\" onclick=\"step(-10)\">&minus;10</button>"
       "<button type=\"button\" class=\"plain\" onclick=\"step(-1)\">&minus;1</button>"
       "<input id=\"ledN\" type=\"number\" min=\"1\" max=\"2048\" value=\"1\" onchange=\"step(0)\">"
       "<button type=\"button\" class=\"plain\" onclick=\"step(1)\">+1</button>"
       "<button type=\"button\" class=\"plain\" onclick=\"step(10)\">+10</button></div>"
       "<button type=\"button\" onclick=\"last()\">This is the last LED</button>"
       "<button type=\"button\" onclick=\"t('all')\">Light the whole strip, dim</button>"
       "<button type=\"button\" class=\"plain\" onclick=\"t('off')\">Stop the test</button>"
       "<p id=\"tMsg\" class=\"note\" role=\"status\"></p></section>";
}

static void powerSection(Out &o, const auth::Session &session) {
  const lc::Settings &s = app::settings;
  const bool supply = s.powerMode == lc::POWER_SUPPLY;
  char amps[12];
  snprintf(amps, sizeof(amps), "%u.%u", s.supplyMa / 1000, (s.supplyMa % 1000) / 100);
  o << "<section id=\"power\"><h2>Power</h2><form method=\"post\" action=\"/power\">";
  csrf(o, session);
  o << "<p>How do the strips get their power? (The ways of the build guide.)</p>"
       "<label class=\"inline\"><input type=\"radio\" name=\"power\" value=\"usb\""
    << (supply ? "" : " checked")
    << "> <b>A.</b> Through the board: a USB charger into the board, and the board's 5V pin feeds the "
       "strip</label><p class=\"note\">All the current passes through the board: the strips may draw 500 mA in "
       "all.</p>"
       "<label class=\"inline\"><input type=\"radio\" name=\"power\" value=\"supply\""
    << (supply ? " checked" : "")
    << "> <b>B, C or D.</b> The strips' current does not pass through the board (a split from the charger, a "
       "supply of their own, a 12 V supply). The charger's or supply's rating:</label> "
       "<input type=\"number\" name=\"amps\" min=\"0.5\" max=\"60\" step=\"0.1\" value=\""
    << amps
    << "\"> A<p class=\"note\">The strips may use 85 % of it; the rest is headroom, and the board's share when the "
       "same supply feeds it.</p>"
       "<label for=\"lvl\">Top brightness, 1 to 100 %</label>"
       "<input id=\"lvl\" type=\"number\" name=\"level\" min=\"1\" max=\"100\" value=\""
    << (long)s.maxLevel
    << "\"><details><summary>What one LED draws (for a strip that is not the usual 5 V kind)</summary>"
       "<label for=\"idle\">One dark LED, &micro;A (300 to 5000)</label>"
       "<input id=\"idle\" type=\"number\" name=\"idle\" min=\"300\" max=\"5000\" value=\""
    << (long)s.idleUa
    << "\"><label for=\"ch\">One colour of one LED at full, mA (5 to 60)</label>"
       "<input id=\"ch\" type=\"number\" name=\"channel\" min=\"5\" max=\"60\" value=\""
    << (long)s.channelMa
    << "\"><p class=\"note\">Lower figures than these would let the device believe a lit strip draws almost "
       "nothing, and the budget would no longer protect the board.</p></details>";
  uint32_t leds = 0;
  for (uint8_t i = 0; i < s.outputCount; i++) leds += s.outputs[i].leds;
  const long budget = lc::budgetMa(s);
  const long dark = (long)(leds * s.idleUa / 1000);
  o << "<p>The strips may draw <b>" << budget << " mA</b>. Dark, they draw about " << dark << " mA.</p>";
  if (dark >= budget) {
    o << "<p class=\"bad\">The dark LEDs alone draw the whole budget, so nothing can be lit. Give the strips a "
         "power supply of their own.</p>";
  }
  o << "<p class=\"note\">When a frame would draw more, the device dims it: first the layers under the top one "
       "(a rack view under a found bottle), then everything. It keeps a little aside for the first LED's "
       "signals.</p><button>Save</button></form></section>";
}

static void wifiSection(Out &o, const auth::Session &session) {
  o << "<section id=\"wifi\"><h2>Wi-Fi</h2>";
  if (net::portalOpen() && !net::online()) {
    o << "<p>You are on the device's set-up network. Choose your home Wi-Fi; the device joins it and this page "
         "shows its new address.</p>";
  }
  o << "<form method=\"post\" action=\"/wifi\">";
  csrf(o, session);
  o << "<label for=\"ssid\">Network</label>"
       "<input id=\"ssid\" type=\"text\" name=\"ssid\" list=\"nets\" maxlength=\"32\" autocomplete=\"off\" "
       "spellcheck=\"false\" required value=\"";
  o.text(net::savedSsid()) << "\"><datalist id=\"nets\"></datalist>"
       "<button type=\"button\" class=\"plain\" onclick=\"scan()\">Look for networks</button>"
       "<label for=\"wp\">Password</label>"
       "<input id=\"wp\" type=\"password\" name=\"password\" maxlength=\"64\" autocomplete=\"off\">"
       "<p class=\"note\">If the device cannot join, it opens its set-up network &ldquo;cellarion-lights&rdquo; "
       "after 20 seconds, and keeps trying the network in the background.</p><button>Join</button></form></section>";
}

static void passwordSection(Out &o, const auth::Session &session) {
  o << "<section id=\"password\"><h2>Password of this page</h2><form method=\"post\" action=\"/password\">";
  csrf(o, session);
  o << "<label for=\"cur\">Current password</label>"
       "<input id=\"cur\" type=\"password\" name=\"current\" maxlength=\"64\" autocomplete=\"current-password\" required>"
       "<label for=\"np1\">New password (8 to 64 characters)</label>"
       "<input id=\"np1\" type=\"password\" name=\"password\" minlength=\"8\" maxlength=\"64\" "
       "autocomplete=\"new-password\" required>"
       "<label for=\"np2\">New password again</label>"
       "<input id=\"np2\" type=\"password\" name=\"again\" minlength=\"8\" maxlength=\"64\" "
       "autocomplete=\"new-password\" required>"
       "<button>Change</button></form></section>";
}

static void firmwareSection(Out &o, const auth::Session &session) {
  o << "<section id=\"firmware\"><h2>Firmware</h2><p>This is firmware " FIRMWARE_VERSION ".</p>";
  if (ota::onTrial())
    o << "<p class=\"warn\">This firmware is new and not kept yet; an upload is refused until it is (30 seconds "
         "after the device is on the network).</p>";
  o << "<form id=\"up\" method=\"post\" enctype=\"multipart/form-data\" action=\"/update?csrf="
    << session.csrf
    << "\"><input type=\"file\" name=\"firmware\" accept=\".bin\" required>"
       "<button>Upload and start</button></form>"
       "<p id=\"upMsg\" class=\"note\" role=\"status\">Use the file cellarion-lights-&hellip;-app.bin of a release. "
       "Keep this page open until it says it is done. The device keeps the firmware it has until the new one has "
       "arrived whole and checks out; if the new one then does not start, the device goes back to this one by "
       "itself within 3 minutes.</p></section>";
}

static void deviceSection(Out &o, const auth::Session &session) {
  o << "<section><h2>Device</h2><div class=\"row\"><form method=\"post\" action=\"/restart\">";
  csrf(o, session);
  o << "<button>Start again</button></form><form method=\"post\" action=\"/logout\">";
  csrf(o, session);
  o << "<button class=\"plain\">Sign out</button></form></div>"
       "<h3>Erase everything</h3><p class=\"note\">Wi-Fi, the password, the server, the token and the strips. The "
       "device starts again with its set-up network, as new.</p>"
       "<form method=\"post\" action=\"/erase\" onsubmit=\"return confirm('Erase everything on this device?')\">";
  csrf(o, session);
  o << "<label class=\"inline\"><input type=\"checkbox\" name=\"sure\" value=\"1\" required> I mean it</label> "
       "<button>Erase</button></form></section>";
}

static void logSection(Out &o) {
  o << "<section><details id=\"logBox\"><summary>Device log (for debugging)</summary>"
       "<pre id=\"log\" style=\"max-height:20rem;overflow:auto;white-space:pre-wrap\">Loading&hellip;</pre>"
       "</details></section>";
}

static const char SCRIPT[] =
    "<script>"
    "const C=document.querySelector('meta[name=csrf]').content,$=i=>document.getElementById(i);"
    "function post(u,d){d.csrf=C;return fetch(u,{method:'POST',body:new URLSearchParams(d)})"
    ".then(r=>r.json()).catch(()=>({error:'No answer from the device.'}))}"
    "function say(s){$('tMsg').textContent=s}"
    "function f(n,o){return document.querySelector('[name='+n+o+']')}"
    "function t(mode,n){const o=$('tOut').value;post('/test',{mode,pin:f('pin',o).value,order:f('order',o).value,"
    "relay:f('relay',o).value,relayLow:document.querySelector('[name=relayLow]').checked?'1':'',"
    "n:n!=null?n:(f('leds',o).value||0)}).then(j=>say(j.error||j.ok))}"
    "function pick(k){let v='';for(let i=0;i<k;i++)v+=$('c'+k+i).value;"
    "if(new Set(v).size<k){say('Each colour once, please.');return}"
    "const s=f('order',$('tOut').value);if(![...s.options].some(x=>x.value==v))s.add(new Option(v,v));"
    "s.value=v;say('Colour order '+v+'. Check it with the button below, then save the strips.')}"
    "function step(d,v){const e=$('ledN'),r=$('ledR');"
    "const n=Math.min(2048,Math.max(1,(v!=null?+v:(+e.value||1))+d));e.value=n;"
    "if(n>+r.max)r.max=Math.min(2048,n*2);r.value=n;t('one',n-1)}"
    "function last(){f('leds',$('tOut').value).value=$('ledN').value;"
    "say('Number of LEDs: '+$('ledN').value+'. Save the strips to keep it.')}"
    "function scan(){const l=$('nets');fetch('/scan').then(r=>r.json()).then(a=>{l.innerHTML='';"
    "for(const n of a){const o=document.createElement('option');o.value=n.ssid;"
    "o.label=n.rssi+' dBm'+(n.open?', open':'');l.append(o)}$('ssid').value='';$('ssid').focus()})}"
    "const up=$('up');up.onsubmit=e=>{e.preventDefault();const file=up.firmware.files[0];if(!file)return;"
    "const x=new XMLHttpRequest(),m=$('upMsg');x.open('POST',up.action);"
    "x.upload.onprogress=p=>{if(p.lengthComputable)m.textContent='Sending: '+Math.round(p.loaded*100/p.total)+' %'};"
    "x.onload=()=>{m.textContent=x.responseText;setTimeout(()=>location.href='/',30000)};"
    "x.onerror=()=>{m.textContent='The upload broke off. The device starts again on the firmware it had; '"
    "+'this page comes back in about 20 seconds.';setTimeout(()=>location.href='/',25000)};"
    "const d=new FormData();d.append('firmware',file);x.send(d);m.textContent='Sending\\u2026'};"
    "{const b=$('logBox'),p=$('log');let h=0;function lg(){if(!b.open)return;fetch('/log').then(r=>r.text())"
    ".then(x=>{const e=p.scrollTop+p.clientHeight>=p.scrollHeight-8;p.textContent=x;if(e)p.scrollTop=p.scrollHeight;"
    "h=setTimeout(lg,3000)}).catch(()=>{h=setTimeout(lg,5000)})}"
    "b.ontoggle=()=>{clearTimeout(h);lg()}}"
    "</script>";

void home(WebServer &server, const auth::Session &session, const char *msg, bool problem) {
  Out o(server, problem ? 400 : 200);
  head(o, &session);
  message(o, msg, problem);
  const bool setUpNetwork = net::portalOpen() && !net::online();
  if (setUpNetwork) wifiSection(o, session);
  nowSection(o);
  serverSection(o, session);
  stripsSection(o, session);
  powerSection(o, session);
  if (!setUpNetwork) wifiSection(o, session);
  passwordSection(o, session);
  firmwareSection(o, session);
  deviceSection(o, session);
  logSection(o);
  o << SCRIPT;
  foot(o);
}

void joining(WebServer &server, const auth::Session &session, const char *ssid) {
  Out o(server);
  head(o, &session);
  o << "<section><h2>Joining &ldquo;";
  o.text(ssid) << "&rdquo;</h2><p id=\"js\">Trying&hellip;</p>";
  if (net::portalOpen() && !net::online()) {
    o << "<p class=\"note\">When it has joined, this page shows the device's address on your network. Then put "
         "your phone back on your home Wi-Fi and open that address. The set-up network closes a minute later.</p>";
  } else {
    o << "<p class=\"note\">The device leaves this network for that one, so this page may stop answering. If it "
         "cannot join, it opens its set-up network &ldquo;cellarion-lights&rdquo; after 20 seconds.</p>";
  }
  o << "</section><script>const $=i=>document.getElementById(i);"
       "function poll(){fetch('/joinstate').then(r=>r.json()).then(j=>{"
       "if(j.state=='ok'){$('js').innerHTML='Joined. Its address on your network: <a href=\"http://'+j.ip+'/\">"
       "http://'+j.ip+'/</a>'}"
       "else if(j.state=='failed'){$('js').innerHTML='It could not join. Check the name and the password and "
       "<a href=\"/\">try again</a>.'}"
       "else setTimeout(poll,2000)}).catch(()=>setTimeout(poll,3000))}poll()</script>";
  foot(o);
}

}  // namespace page
