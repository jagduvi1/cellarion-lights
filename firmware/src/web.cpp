// SPDX-License-Identifier: AGPL-3.0-or-later
#include "web.h"

#include <ArduinoJson.h>
#include <WebServer.h>
#include <WiFi.h>

#include "app.h"
#include "auth.h"
#include "lights.h"
#include "log.h"
#include "net.h"
#include "ota.h"
#include "page.h"
#include "settings.h"
#include "store.h"
#include "stream.h"
#include "textutil.h"
#include "webguard.h"

namespace web {

// The server is this firmware's own copy of the core's (lib/WebServer, see
// its NOTICE): every request ends within a bounded time and size.
static WebServer server(80);

// ---- Who may ask --------------------------------------------------------------

static bool hostAllowed() { return lc::pageHostAllowed(server.hostHeader().c_str(), app::deviceName); }

static bool originOk() { return lc::originAllowed(server.header("Origin").c_str(), server.hostHeader().c_str()); }

static void redirect(const char *to) {
  page::commonHeaders(server);
  server.sendHeader("Location", to);
  server.send(303, "text/plain", "");
}

static void toPortal() {
  char to[40];
  snprintf(to, sizeof(to), "http://%s/", net::portalIp().toString().c_str());
  server.sendHeader("Location", to);
  server.send(302, "text/plain", "");
}

// False when the request was answered here: a foreign name.
static bool guard() {
  if (hostAllowed()) return true;
  if (net::portalOpen()) toPortal();
  else server.send(400, "text/plain", "Open this page by the device's address or name.");
  return false;
}

// guard() for a POST, which must also come from the device's own page.
static bool postGuard() {
  if (!guard()) return false;
  if (originOk()) return true;
  server.send(403, "text/plain", "This was sent from another web page. Open the device's own page and try again.");
  return false;
}

static const auth::Session *session() { return auth::find(server.header("Cookie").c_str()); }

static bool csrfOk(const auth::Session *s) { return s && lc::sameText(server.arg("csrf").c_str(), s->csrf); }

// The signed-in session of a form post, or nullptr after answering.
static const auth::Session *formSession() {
  if (!postGuard()) return nullptr;
  const auth::Session *s = session();
  if (!s) {
    redirect("/");
    return nullptr;
  }
  if (!csrfOk(s)) {
    server.send(403, "text/plain", "This form is out of date. Open the page again.");
    return nullptr;
  }
  return s;
}

static void sendJson(int status, JsonDocument &doc) {
  String body;
  serializeJson(doc, body);
  page::commonHeaders(server);
  server.send(status, "application/json", body);
}

static void jsonMessage(int status, const char *key, const char *text) {
  JsonDocument doc;
  doc[key] = text;
  sendJson(status, doc);
}

static void setCookie(const char *value, bool clear) {
  char cookie[96];
  if (clear) snprintf(cookie, sizeof(cookie), "cl_sid=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
  else snprintf(cookie, sizeof(cookie), "cl_sid=%s; Path=/; HttpOnly; SameSite=Strict", value);
  server.sendHeader("Set-Cookie", cookie);
}

// ---- Pages ------------------------------------------------------------------------

static const char *messageFor(const String &key) {
  if (key == "server") return "Saved. The device connects to the server now.";
  if (key == "server-token")
    return "Saved. The server changed (its name, its port, or http and https), so the saved token was cleared: "
           "paste a token for this server.";
  if (key == "strips") return "The strips are saved.";
  if (key == "power") return "Saved.";
  if (key == "password") return "The password is changed. Every other browser is signed out.";
  if (key == "welcome") return "The password is saved. Now connect the device to Cellarion below.";
  return nullptr;
}

// The form that chooses the first password carries this; see page.h.
static char setupNonce[33] = "";

static void choosePassword(const char *problem) {
  uint8_t bytes[16];
  esp_fill_random(bytes, sizeof(bytes));
  lc::hexEncode(bytes, sizeof(bytes), setupNonce);
  page::choosePassword(server, problem, setupNonce, auth::claimState() == lc::Claim::CLOSED);
}

static void onRoot() {
  if (!guard()) return;
  if (!auth::hasPassword()) {
    choosePassword(nullptr);
    return;
  }
  const auth::Session *s = session();
  if (!s) {
    page::signIn(server, nullptr);
    return;
  }
  page::home(server, *s, messageFor(server.arg("m")), false);
}

// Whether the first password may be chosen now; the page asks every few
// seconds while it waits for the BOOT press.
static void onClaim() {
  if (!guard()) return;
  JsonDocument doc;
  if (auth::hasPassword()) {
    doc["state"] = "done";
  } else {
    const lc::Claim::State c = auth::claimState();
    doc["state"] = c == lc::Claim::OPEN ? "open" : c == lc::Claim::PRESS ? "press" : "closed";
    doc["leftS"] = auth::claimSecondsLeft();
  }
  sendJson(200, doc);
}

static void signInAnswer(const auth::Session *s, const char *to) {
  setCookie(s->id, false);
  redirect(to);
}

static void onSetup() {
  if (!postGuard()) return;
  if (auth::hasPassword()) {
    redirect("/");
    return;
  }
  if (!setupNonce[0] || !lc::sameText(server.arg("nonce").c_str(), setupNonce)) {
    choosePassword("This form is out of date. Choose the password again.");
    return;
  }
  const lc::Claim::State claim = auth::claimState();
  if (claim != lc::Claim::OPEN) {
    choosePassword(claim == lc::Claim::PRESS ? "Press the BOOT button on the board once first, then save again."
                                             : nullptr);
    return;
  }
  const String pw = server.arg("password");
  if (pw != server.arg("again")) {
    choosePassword("The two passwords differ.");
    return;
  }
  if (!auth::setPassword(pw.c_str())) {
    choosePassword("The password must be 8 to 64 characters.");
    return;
  }
  setupNonce[0] = '\0';
  LOG("[page] password chosen");
  signInAnswer(auth::start(), "/?m=welcome");
}

static void onLogin() {
  if (!postGuard()) return;
  uint32_t waitS = 0;
  const auth::Check c = auth::check(server.arg("password").c_str(), waitS);
  if (c == auth::CHECK_OK) {
    signInAnswer(auth::start(), "/");
    return;
  }
  char why[160];
  if (c == auth::CHECK_WAIT)
    snprintf(why, sizeof(why),
             "Too many wrong passwords. Try again in %lu seconds, or press the BOOT button on the board once.",
             (unsigned long)waitS);
  else if (waitS)
    snprintf(why, sizeof(why), "Wrong password. Try again in %lu seconds, or press the BOOT button on the board once.",
             (unsigned long)waitS);
  else
    snprintf(why, sizeof(why), "Wrong password.");
  page::signIn(server, why);
}

static void onLogout() {
  const auth::Session *s = formSession();
  if (!s) return;
  auth::end(s->id);
  setCookie("", true);
  redirect("/");
}

static void onPassword() {
  const auth::Session *s = formSession();
  if (!s) return;
  uint32_t waitS = 0;
  const auth::Check c = auth::check(server.arg("current").c_str(), waitS);
  if (c != auth::CHECK_OK) {
    page::home(server, *s, c == auth::CHECK_WAIT ? "Too many wrong passwords; wait a while." : "The current password is wrong.",
               true);
    return;
  }
  const String pw = server.arg("password");
  if (pw != server.arg("again")) {
    page::home(server, *s, "The two new passwords differ.", true);
    return;
  }
  if (!auth::setPassword(pw.c_str())) {
    page::home(server, *s, "The password must be 8 to 64 characters.", true);
    return;
  }
  LOG("[page] password changed");
  signInAnswer(auth::start(), "/?m=password");
}

static void onServer() {
  const auth::Session *s = formSession();
  if (!s) return;
  lc::Settings next = app::settings;
  const String typed = server.arg("server");
  if (typed.length() >= sizeof(next.server)) {  // refused, never cut short into another address
    page::home(server, *s, "The server address is too long.", true);
    return;
  }
  snprintf(next.server, sizeof(next.server), "%s", typed.c_str());
  lc::trimServer(next.server);
  const String token = server.arg("token");
  const char *problem = lc::serverProblem(next.server);
  if (!problem && token.length()) problem = lc::tokenProblem(token.c_str());
  if (problem) {
    page::home(server, *s, problem, true);
    return;
  }
  bool cleared = false;
  if (token.length()) {
    snprintf(next.token, sizeof(next.token), "%s", token.c_str());
  } else if (next.token[0] && !lc::sameServer(app::settings.server, next.server)) {
    next.token[0] = '\0';  // a saved token never follows a server to another name, port or scheme
    cleared = true;
  }
  app::settings = next;
  store::saveServer(next);
  LOG("[page] server saved%s", cleared ? "; the token was cleared" : "");
  app::serverChanged();
  redirect(cleared ? "/?m=server-token" : "/?m=server");
}

// A relay GPIO from the form: empty = none; a number that is no GPIO is kept as one the checks refuse.
static uint8_t relayArg(const char *name) {
  const String v = server.arg(name);
  if (!v.length()) return lc::NO_RELAY;
  const long n = v.toInt();
  return (uint8_t)(n < 0 || n >= lc::NO_RELAY ? lc::NO_RELAY - 1 : n);
}

static void onStrips() {
  const auth::Session *s = formSession();
  if (!s) return;
  lc::OutputCfg outs[lc::MAX_OUTPUTS];
  uint8_t count = 0;
  bool gap = false;
  for (uint8_t o = 0; o < lc::MAX_OUTPUTS; o++) {
    char name[12];
    snprintf(name, sizeof(name), "leds%u", o);
    const long leds = server.hasArg(name) ? server.arg(name).toInt() : 0;
    snprintf(name, sizeof(name), "pin%u", o);
    outs[o].pin = (uint8_t)server.arg(name).toInt();
    snprintf(name, sizeof(name), "relay%u", o);
    outs[o].relay = relayArg(name);
    snprintf(name, sizeof(name), "order%u", o);
    snprintf(outs[o].order, sizeof(outs[o].order), "%s", server.arg(name).c_str());
    for (char *c = outs[o].order; *c; c++) *c = (char)toupper((unsigned char)*c);
    outs[o].leds = (uint16_t)(leds < 0 ? 0 : leds > 65535 ? 65535 : leds);
    if (leds > 0) {
      if (count < o) gap = true;
      count = o + 1;
    }
  }
  char problem[96] = "";
  if (count == 0) snprintf(problem, sizeof(problem), "Strip 1 needs its number of LEDs.");
  else if (gap) snprintf(problem, sizeof(problem), "A strip is empty while one after it is used; strips keep their numbers.");
  else lc::outputsProblem(outs, count, problem, sizeof(problem));
  if (problem[0]) {
    page::home(server, *s, problem, true);
    return;
  }
  lc::Settings next = app::settings;
  next.outputCount = count;
  for (uint8_t o = 0; o < count; o++) next.outputs[o] = outs[o];
  next.relayLow = server.arg("relayLow") == "1";
  lc::sanitize(next);
  app::settings = next;
  store::saveStrips(next);
  LOG("[page] strips saved: %u", count);
  app::stripsChanged();
  redirect("/?m=strips");
}

static void onPower() {
  const auth::Session *s = formSession();
  if (!s) return;
  lc::Settings next = app::settings;
  next.powerMode = server.arg("power") == "supply" ? lc::POWER_SUPPLY : lc::POWER_USB;
  const float amps = server.arg("amps").toFloat();
  const long level = server.arg("level").toInt();
  const long idle = server.arg("idle").toInt();
  const long channel = server.arg("channel").toInt();
  if (next.powerMode == lc::POWER_SUPPLY && !(amps >= 0.5f && amps <= 60.0f)) {
    page::home(server, *s, "The supply's rating must be 0.5 to 60 A.", true);
    return;
  }
  if (level < 1 || level > 100 || idle < lc::MIN_IDLE_UA || idle > 5000 || channel < lc::MIN_CHANNEL_MA ||
      channel > 60) {
    page::home(server, *s, "Top brightness 1 to 100 %, a dark LED 300 to 5000 µA, one colour 5 to 60 mA.", true);
    return;
  }
  if (next.powerMode == lc::POWER_SUPPLY) next.supplyMa = (uint16_t)(amps * 1000.0f + 0.5f);
  next.maxLevel = (uint8_t)level;
  next.idleUa = (uint16_t)idle;
  next.channelMa = (uint8_t)channel;
  lc::sanitize(next);
  app::settings = next;
  store::savePower(next);
  LOG("[page] power saved: %u mA, top %u %%", lc::budgetMa(next), next.maxLevel);
  app::stripsChanged();
  redirect("/?m=power");
}

static void onWifi() {
  const auth::Session *s = formSession();
  if (!s) return;
  const String ssid = server.arg("ssid");
  const String pw = server.arg("password");
  if (ssid.length() < 1 || ssid.length() > 32 || pw.length() > 64 || (pw.length() > 0 && pw.length() < 8)) {
    page::home(server, *s, "A network name of 1 to 32 characters, and a password of 8 to 64 (or none for an open network).", true);
    return;
  }
  page::joining(server, *s, ssid.c_str());
  delay(200);  // let the answer leave before the radio changes
  net::join(ssid.c_str(), pw.c_str());
  app::wifiChanged();
}

static void onJoinState() {
  if (!guard()) return;
  if (!session()) {
    jsonMessage(401, "error", "Sign in first.");
    return;
  }
  JsonDocument doc;
  const net::JoinResult r = net::joinResult();
  doc["state"] = r == net::JOIN_OK ? "ok" : r == net::JOIN_FAILED ? "failed" : "trying";
  if (r == net::JOIN_OK) doc["ip"] = net::ip().toString();
  sendJson(200, doc);
}

static void onScan() {
  if (!guard()) return;
  if (!session()) {
    jsonMessage(401, "error", "Sign in first.");
    return;
  }
  const int n = WiFi.scanNetworks();
  JsonDocument doc;
  JsonArray list = doc.to<JsonArray>();
  for (int i = 0; i < n && i < 30; i++) {
    if (!WiFi.SSID(i).length()) continue;
    JsonObject net = list.add<JsonObject>();
    net["ssid"] = WiFi.SSID(i);
    net["rssi"] = WiFi.RSSI(i);
    net["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  sendJson(200, doc);
}

static void onLog() {
  if (!guard()) return;
  if (!session()) {
    jsonMessage(401, "error", "Sign in first.");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain; charset=utf-8", logbuf::text());
}

static void onTest() {
  if (!postGuard()) return;
  const auth::Session *s = session();
  if (!s || !csrfOk(s)) {
    jsonMessage(403, "error", "Sign in again.");
    return;
  }
  const String mode = server.arg("mode");
  const uint8_t pin = (uint8_t)server.arg("pin").toInt();
  const long n = server.arg("n").toInt();
  const String order = server.arg("order");
  lights::TestMode m = lights::TEST_OFF;
  const char *ok = "The test is stopped.";
  char text[96];
  if (mode == "c3") {
    m = lights::TEST_CHANNELS3;
    ok = "The first three LEDs are lit. What colour does each show?";
  } else if (mode == "c4") {
    m = lights::TEST_CHANNELS4;
    ok = "The first four LEDs are lit. What colour does each show?";
  } else if (mode == "order") {
    m = lights::TEST_ORDER;
    ok = "LED 1 should be red, LED 2 green, LED 3 blue (and LED 4 white). If not, find the order again.";
  } else if (mode == "one") {
    m = lights::TEST_ONE_LED;
    snprintf(text, sizeof(text), "LED %ld is lit, alone.", n + 1);
    ok = text;
  } else if (mode == "all") {
    m = lights::TEST_ALL;
    ok = "The strip is lit, dim, up to the number of LEDs given. Does it end where the strip ends?";
  }
  const char *problem = lights::test(m, pin, order.c_str(), (uint16_t)(n < 0 ? 0 : n > 65535 ? 65535 : n),
                                     relayArg("relay"), server.arg("relayLow") == "1");
  if (problem) jsonMessage(400, "error", problem);
  else jsonMessage(200, "ok", ok);
}

static void onRestart() {
  if (!formSession()) return;
  page::notice(server, "Starting again", "The device starts again. This page comes back in about 20 seconds.", 20);
  app::restartSoon(1000);
}

static void onErase() {
  if (!formSession()) return;
  if (server.arg("sure") != "1") {
    redirect("/");
    return;
  }
  setCookie("", true);
  page::notice(server, "Erased",
               "Everything is erased. The device starts again and opens its set-up network "
               "\"cellarion-lights\".",
               0);
  delay(300);
  app::factoryReset();
}

// ---- Firmware upload ----------------------------------------------------------------

static bool uploadAllowed = false;
static const char *uploadRefusal = nullptr;  // why the last file was refused
static int uploadRefusalStatus = 403;

static const char *refuseUpload(int &status) {
  status = 403;
  if (!hostAllowed() || !originOk()) return "This upload was sent from another web page. Open the device's own page.";
  const auth::Session *s = session();
  if (!s || !csrfOk(s)) return "Sign in again, then upload.";
  if (ota::onTrial()) {
    // An upload now would overwrite the firmware this one goes back to.
    status = 409;
    return "The firmware that runs now is new and not kept yet: that happens once the device has been on the "
           "network for 30 seconds. Upload again in a minute.";
  }
  return nullptr;
}

static void onUploadPart(HTTPUpload &up) {
  if (up.status == UPLOAD_FILE_START) {
    uploadRefusal = refuseUpload(uploadRefusalStatus);
    uploadAllowed = !uploadRefusal;
    if (!uploadAllowed) {
      up.status = UPLOAD_FILE_ABORTED;  // refused: the server reads past the file (lib/WebServer/NOTICE)
      return;
    }
    stream::stop();  // free the memory and the radio for the upload
    ota::uploadStart();
  } else if (!uploadAllowed) {
    return;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    ota::uploadWrite(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    ota::uploadEnd();
    // Restart whether or not the answer reaches the browser: the new firmware
    // when it checked out, else the old one (the stream was stopped for this).
    app::restartSoon(3000);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    // The server answers nothing after a broken upload, so the restart is
    // asked for here.
    uploadAllowed = false;
    ota::uploadAborted();
    app::restartSoon(1500);
  }
}

static void onUploadDone() {
  if (!uploadAllowed) {
    page::commonHeaders(server);
    server.send(uploadRefusal ? uploadRefusalStatus : 400, "text/plain",
                uploadRefusal ? uploadRefusal : "Choose the firmware file, then upload.");
    uploadRefusal = nullptr;
    return;
  }
  uploadAllowed = false;
  page::commonHeaders(server);
  if (ota::uploadError()[0]) {
    String text = String(ota::uploadError()) + " The device starts again on the firmware it had.";
    server.send(400, "text/plain", text);
    app::restartSoon(1500);
    return;
  }
  server.send(200, "text/plain",
              "Done. The device starts the new firmware; this page comes back in about 30 seconds. If the new "
              "firmware does not get its page up, the device goes back to this one by itself.");
  app::restartSoon(1500);
}

// POST /update with a multipart form, and nothing else. A handler of its own
// because the core's handler for a route with an upload function also takes
// a request of any other type (text/plain, urlencoded, empty) as "raw" data
// and calls that function, where server.upload() then refers to no upload.
class UpdateHandler : public RequestHandler {
 public:
  bool canHandle(HTTPMethod method, String uri) override { return method == HTTP_POST && uri == "/update"; }
  bool canUpload(String uri) override { return uri == "/update"; }
  bool canRaw(String) override { return false; }
  bool handle(WebServer &, HTTPMethod method, String uri) override {
    if (!canHandle(method, uri)) return false;
    onUploadDone();
    return true;
  }
  void upload(WebServer &, String, HTTPUpload &up) override { onUploadPart(up); }
};

static void onNotFound() {
  if (net::portalOpen() && !hostAllowed()) {
    toPortal();  // what makes a phone open the set-up page
    return;
  }
  server.send(404, "text/plain", "Not here.");
}

void begin() {
  static const char *headers[] = {"Cookie", "Origin"};
  server.collectHeaders(headers, 2);
  server.on("/", HTTP_GET, onRoot);
  server.on("/claim", HTTP_GET, onClaim);
  server.on("/setup", HTTP_POST, onSetup);
  server.on("/login", HTTP_POST, onLogin);
  server.on("/logout", HTTP_POST, onLogout);
  server.on("/password", HTTP_POST, onPassword);
  server.on("/server", HTTP_POST, onServer);
  server.on("/strips", HTTP_POST, onStrips);
  server.on("/power", HTTP_POST, onPower);
  server.on("/wifi", HTTP_POST, onWifi);
  server.on("/joinstate", HTTP_GET, onJoinState);
  server.on("/scan", HTTP_GET, onScan);
  server.on("/log", HTTP_GET, onLog);
  server.on("/test", HTTP_POST, onTest);
  server.on("/restart", HTTP_POST, onRestart);
  server.on("/erase", HTTP_POST, onErase);
  server.addHandler(new UpdateHandler());
  server.onNotFound(onNotFound);
  server.begin();
}

void loop() { server.handleClient(); }

}  // namespace web
