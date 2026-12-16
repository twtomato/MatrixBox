// MatrixBox — HTTP server: web app, REST API, setup portal, OTA
// SPDX-License-Identifier: MIT
#include "app.h"
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <time.h>
#if defined(ESP8266)
  #include <Updater.h>
  extern "C" uint32_t _FS_start;
  extern "C" uint32_t _FS_end;
  constexpr size_t MAX_BODY = 16384;
#else
  #include <Update.h>
  constexpr size_t MAX_BODY = 32768;
#endif

static AsyncWebServer server(80);

// ---------------------------------------------------------------- loop <-> handler hand-off
// Handlers never touch the display, files or config directly: they queue a command that
// webLoop() executes in loop() context, and they read snapshots that the loop refreshes.
#if defined(ESP8266)
struct Lock { Lock() {} };
#else
static SemaphoreHandle_t mtx = xSemaphoreCreateMutex();
struct Lock { Lock() { xSemaphoreTake(mtx, portMAX_DELAY); } ~Lock() { xSemaphoreGive(mtx); } };
#endif

enum CmdKind { C_NEXT, C_PREV, C_PREVIEW, C_MSG, C_CARDS, C_CONFIG, C_BRIGHT, C_ORIENT,
               C_SECRET, C_TEST, C_REBOOT, C_FACTORY, C_SETUP, C_SCAN };
struct Cmd { CmdKind kind; String a; int i; };
static std::vector<Cmd> cmds;
static String snapState = "{}", snapFrame = "", snapConfig = "{}", snapSecrets = "[]", snapScan = "[]";
static String adminPass, pushToken, applyError;
static uint32_t applySeq = 0;
static bool otaAllowed = false, rebootAt = false;
// A filesystem OTA replaces the whole LittleFS image. Keep the user's settings in RAM and write them
// back before rebooting, so updating the web app does not wipe Wi-Fi, passwords and cards.
static const char *const KEEP_FILES[] = {"/config.json", "/cards.json", "/secrets.json"};
static String keptFiles[3];
static bool fsOta = false, restoreFs = false;
static uint32_t rebootTime = 0;

static void queueCmd(CmdKind k, const String &a = "", int i = 0) {
  Lock l;
  if (cmds.size() < 16) cmds.push_back({k, a, i});
}

static String snap(const String &s) { Lock l; return s; }

static bool authed(AsyncWebServerRequest *r) {
  String p = snap(adminPass);
  if (p.isEmpty()) return true;                       // not set yet (first setup)
  return r->authenticate("admin", p.c_str());
}

#define REQUIRE_AUTH(r) do { if (!authed(r)) { (r)->requestAuthentication("MatrixBox"); return; } } while (0)

// Display strings carry device glyphs as single bytes 0x80-0xFF, which are not valid UTF-8.
// Keep real UTF-8 sequences, and send each stray byte as U+0080..U+00FF so the web UI can map it.
String glyphsToUtf8(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  const uint8_t *p = (const uint8_t *)in.c_str();
  size_t n = in.length();
  for (size_t i = 0; i < n; i++) {
    uint8_t c = p[i];
    if (c < 0x80) { out += (char)c; continue; }
    uint8_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    bool valid = len && c >= 0xC2 && i + len <= n;
    for (uint8_t k = 1; valid && k < len; k++) valid = (p[i + k] & 0xC0) == 0x80;
    if (valid) { for (uint8_t k = 0; k < len; k++) out += (char)p[i + k]; i += len - 1; continue; }
    out += (char)(0xC0 | (c >> 6));
    out += (char)(0x80 | (c & 0x3F));
  }
  return out;
}

static void sendJson(AsyncWebServerRequest *r, const String &s, int code = 200) {
  AsyncWebServerResponse *res = r->beginResponse(code, "application/json", s);
  res->addHeader("Cache-Control", "no-store");
  r->send(res);
}

// Request bodies are collected into a malloc'd buffer (freed by the library).
static void onBody(AsyncWebServerRequest *r, uint8_t *data, size_t len, size_t index, size_t total) {
  if (total > MAX_BODY) return;
  if (index == 0) {
    r->_tempObject = malloc(total + 1);
    if (!r->_tempObject) return;
  }
  if (!r->_tempObject) return;
  memcpy((uint8_t *)r->_tempObject + index, data, len);
  if (index + len == total) ((char *)r->_tempObject)[total] = 0;
}
static String bodyOf(AsyncWebServerRequest *r) { return r->_tempObject ? String((char *)r->_tempObject) : String(); }

static const char *mimeFor(const String &p) {
  if (p.endsWith(".html")) return "text/html";
  if (p.endsWith(".js")) return "application/javascript";
  if (p.endsWith(".css")) return "text/css";
  if (p.endsWith(".svg")) return "image/svg+xml";
  if (p.endsWith(".png")) return "image/png";
  if (p.endsWith(".json")) return "application/json";
  if (p.endsWith(".ico")) return "image/x-icon";
  return "text/plain";
}

static const char SETUP_HTML[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="zh-Hant"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>MatrixBox 設定</title>
<style>body{margin:0;background:#0E1116;color:#E8ECF2;font:16px system-ui,sans-serif;padding:24px}
h1{font-size:22px}label{display:block;margin:16px 0 6px;color:#9AA4B2;font-size:13px}
input{width:100%;box-sizing:border-box;background:#1F242D;border:1px solid #2A303B;border-radius:10px;padding:12px;color:#E8ECF2;font-size:16px}
button{margin-top:22px;width:100%;padding:14px;border:0;border-radius:12px;background:#FF5A4E;color:#fff;font-size:16px;font-weight:600}
p{color:#9AA4B2;font-size:13px}</style></head><body>
<h1>MatrixBox 初次設定</h1>
<form method="post" action="/setup">
<label>裝置名稱（網址會是 http://名稱.local）</label><input name="name" value="matrixbox" pattern="[a-zA-Z0-9-]+" required>
<label>Wi-Fi 名稱</label><input name="ssid" list="nets" required><datalist id="nets"></datalist>
<label>Wi-Fi 密碼</label><input name="pass" type="password">
<label>管理密碼（至少 6 碼，之後登入用，帳號 admin）</label><input name="admin" type="password" minlength="6" required>
<button>儲存並重新開機</button></form>
<p>只支援 2.4 GHz Wi-Fi。</p>
<script>fetch('/api/scan').then(r=>r.json()).then(a=>{const d=document.getElementById('nets');a.forEach(n=>{const o=document.createElement('option');o.value=n;d.appendChild(o)})}).catch(()=>{});
setTimeout(()=>fetch('/api/scan').then(r=>r.json()).then(a=>{const d=document.getElementById('nets');d.innerHTML='';a.forEach(n=>{const o=document.createElement('option');o.value=n;d.appendChild(o)})}),4000);</script>
</body></html>)HTML";

static void serveFile(AsyncWebServerRequest *r, String path) {
  if (path.endsWith("/")) path += "index.html";
  String fp = "/www" + path;
  if (LittleFS.exists(fp + ".gz")) {
    AsyncWebServerResponse *res = r->beginResponse(LittleFS, fp + ".gz", mimeFor(path));
    res->addHeader("Content-Encoding", "gzip");
    r->send(res);
  } else if (LittleFS.exists(fp)) {
    r->send(LittleFS, fp, mimeFor(path));
  } else {
    r->send(404, "text/plain", "not found");
  }
}

// While a blocking TLS fetch or MQTT-over-TLS connect runs, the ESP8266 heap drops to ~1 KB. A web request
// arriving then (the phone page polls /api/frame every 400 ms) aborted the box with "Unhandled C++
// exception: OOM" when the handler allocated its response. Requests in that window are dropped before any
// handler runs; the web app retries.
static volatile bool webBusy = false;
void webSetBusy(bool busy) { webBusy = busy; }

void webBegin() {
  server.addMiddleware([](AsyncWebServerRequest *r, ArMiddlewareNext next) {
    if (webBusy) { r->abort(); return; }
    next();
  });
  adminPass = getSecret("_admin");
  pushToken = getSecret("_push");

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    if (netInSetupMode() && snap(adminPass).isEmpty()) { r->send(200, "text/html", FPSTR(SETUP_HTML)); return; }
    REQUIRE_AUTH(r);
    serveFile(r, "/");
  });

  server.on("/setup", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!snap(adminPass).isEmpty()) REQUIRE_AUTH(r);
    JsonDocument d;
    for (const char *k : {"name", "ssid", "pass", "admin"})
      if (r->hasParam(k, true)) d[k] = r->getParam(k, true)->value();
    String admin = d["admin"] | "";
    if (String(d["ssid"] | "").isEmpty() || admin.length() < 6) {
      r->send(400, "text/plain; charset=utf-8", "需要 Wi-Fi 名稱，管理密碼至少 6 碼");
      return;
    }
    String s; serializeJson(d, s);
    queueCmd(C_SETUP, s);
    r->send(200, "text/html; charset=utf-8",
            "<meta name=viewport content='width=device-width'><body style='font:18px system-ui;padding:24px'>"
            "已儲存，重新開機中。請把手機連回家裡的 Wi-Fi，再開 <b>http://" + String(d["name"] | "matrixbox") + ".local</b>"
            "（或看時鐘上捲動的 IP）。</body>");
  });

  server.on("/api/scan", HTTP_GET, [](AsyncWebServerRequest *r) {
    queueCmd(C_SCAN);
    sendJson(r, snap(snapScan));
  });

  server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest *r) { REQUIRE_AUTH(r); sendJson(r, snap(snapState)); });
  server.on("/api/frame", HTTP_GET, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    sendJson(r, "{\"w\":" + String(displayWidth()) + ",\"h\":8,\"cols\":\"" + snap(snapFrame) + "\"}");
  });

  server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest *r) { REQUIRE_AUTH(r); sendJson(r, snap(snapConfig)); });
  server.on("/api/config", HTTP_PUT, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    String b = bodyOf(r);
    JsonDocument d;
    if (deserializeJson(d, b)) { sendJson(r, "{\"ok\":false,\"error\":\"bad JSON\"}", 400); return; }
    queueCmd(C_CONFIG, b);
    sendJson(r, "{\"ok\":true}");
  }, nullptr, onBody);

  server.on("/api/cards", HTTP_GET, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    if (LittleFS.exists("/cards.json")) r->send(LittleFS, "/cards.json", "application/json");
    else sendJson(r, "{\"matrixbox\":1,\"cards\":[],\"rules\":[]}");
  });
  server.on("/api/cards", HTTP_PUT, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    String b = bodyOf(r);
    if (b.isEmpty()) { sendJson(r, "{\"ok\":false,\"error\":\"empty or too large\"}", 413); return; }
    // Parsed and validated once, in the loop (applyCardsJson -> applyError). Parsing here as well
    // doubled the peak heap on ESP8266 while MQTT TLS was holding ~20 KB.
    if (b[0] != '{') { sendJson(r, "{\"ok\":false,\"error\":\"bad JSON\"}", 400); return; }
    uint32_t seq;
    { Lock l; seq = applySeq + 1; }
    queueCmd(C_CARDS, b);
    sendJson(r, "{\"ok\":true,\"seq\":" + String(seq) + "}");
  }, nullptr, onBody);

  server.on("/api/control", HTTP_POST, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    JsonDocument d;
    deserializeJson(d, bodyOf(r));
    String a = d["action"] | "";
    if (a == "next") queueCmd(C_NEXT);
    else if (a == "prev") queueCmd(C_PREV);
    else if (a == "preview") queueCmd(C_PREVIEW, d["id"] | "");
    else if (a == "brightness") queueCmd(C_BRIGHT, "", d["value"] | 3);
    else if (a == "orient") queueCmd(C_ORIENT, "", d["value"] | -1);
    else if (a == "reboot") queueCmd(C_REBOOT);
    else if (a == "factory") queueCmd(C_FACTORY);
    else { sendJson(r, "{\"ok\":false,\"error\":\"unknown action\"}", 400); return; }
    sendJson(r, "{\"ok\":true}");
  }, nullptr, onBody);

  // Push a message: admin login, or ?token= / "token" field with the push token.
  auto msgHandler = [](AsyncWebServerRequest *r) {
    JsonDocument d;
    String b = bodyOf(r);
    if (b.length()) deserializeJson(d, b);
    for (const char *k : {"text", "token", "priority", "effect", "repeat", "hold"})
      if (r->hasParam(k)) d[k] = r->getParam(k)->value();
    String tok = d["token"] | "";
    String pt = snap(pushToken);
    if (!(pt.length() && tok == pt) && !authed(r)) { r->requestAuthentication("MatrixBox"); return; }
    if (String(d["text"] | "").isEmpty()) { sendJson(r, "{\"ok\":false,\"error\":\"text required\"}", 400); return; }
    d.remove("token");
    String s; serializeJson(d, s);
    queueCmd(C_MSG, s);
    sendJson(r, "{\"ok\":true}");
  };
  server.on("/api/message", HTTP_POST, msgHandler, nullptr, onBody);
  server.on("/api/message", HTTP_GET, msgHandler);

  server.on("/api/test", HTTP_POST, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    queueCmd(C_TEST, bodyOf(r));
    sendJson(r, "{\"ok\":true}");
  }, nullptr, onBody);
  server.on("/api/test", HTTP_GET, [](AsyncWebServerRequest *r) { REQUIRE_AUTH(r); sendJson(r, testResultJson()); });

  server.on("/api/secrets", HTTP_GET, [](AsyncWebServerRequest *r) { REQUIRE_AUTH(r); sendJson(r, snap(snapSecrets)); });
  server.on("/api/secrets", HTTP_PUT, [](AsyncWebServerRequest *r) {
    REQUIRE_AUTH(r);
    JsonDocument d;
    if (deserializeJson(d, bodyOf(r)) || !d["name"].is<const char *>()) { sendJson(r, "{\"ok\":false}", 400); return; }
    String n = d["name"].as<String>();
    if (n.startsWith("_") && n != "_mqtt" && n != "_push" && n != "_admin" && n != "_wifi") { sendJson(r, "{\"ok\":false}", 400); return; }
    if (n == "_admin" && String(d["value"] | "").length() < 6) { sendJson(r, "{\"ok\":false,\"error\":\"min 6\"}", 400); return; }
    String s; serializeJson(d, s);
    queueCmd(C_SECRET, s);
    sendJson(r, "{\"ok\":true}");
  }, nullptr, onBody);

  // OTA: multipart upload, field "firmware" or "filesystem"
  server.on("/update", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!otaAllowed) { r->requestAuthentication("MatrixBox"); return; }
    bool ok = !Update.hasError();
    sendJson(r, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"update failed\"}", ok ? 200 : 500);
    if (ok) queueCmd(C_REBOOT);
  }, [](AsyncWebServerRequest *r, const String &filename, size_t index, uint8_t *data, size_t len, bool final) {
    if (index == 0) {
      otaAllowed = authed(r);
      if (!otaAllowed) return;
      bool fs = r->hasParam("fs") || filename.indexOf("littlefs") >= 0;
      fsOta = fs;
      if (fs) {
        for (int i = 0; i < 3; i++) {
          File f = LittleFS.open(KEEP_FILES[i], "r");
          keptFiles[i] = f ? f.readString() : String();
          if (f) f.close();
        }
      }
      Serial.printf("[ota] %s %s\n", fs ? "filesystem" : "firmware", filename.c_str());
#if defined(ESP8266)
      Update.runAsync(true);
      size_t max = fs ? ((size_t)&_FS_end - (size_t)&_FS_start)
                      : ((ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000);
      if (fs) LittleFS.end();
      Update.begin(max, fs ? U_FS : U_FLASH);
#else
      Update.begin(UPDATE_SIZE_UNKNOWN, fs ? U_SPIFFS : U_FLASH);
#endif
    }
    if (!otaAllowed) return;
    if (len) Update.write(data, len);
    if (final) {
      Update.end(true);
      if (fsOta && !Update.hasError()) restoreFs = true;
    }
  });

  server.onNotFound([](AsyncWebServerRequest *r) {
    if (netInSetupMode() && snap(adminPass).isEmpty()) {     // captive portal
      r->redirect("http://" + WiFi.softAPIP().toString() + "/");
      return;
    }
    if (r->method() != HTTP_GET) { r->send(404); return; }
    REQUIRE_AUTH(r);
    serveFile(r, r->url());
  });

  server.begin();
  Serial.println("[web] server started");
}

// ---------------------------------------------------------------- loop side
static void refreshSecretsSnapshot() {
  JsonDocument d;
  secretsList(d.to<JsonArray>());
  String s; serializeJson(d, s);
  Lock l;
  snapSecrets = s;
  adminPass = getSecret("_admin");
  pushToken = getSecret("_push");
}

static void refreshConfigSnapshot() {
  JsonDocument d;
  configToJson(d);
  d["chip"] = MB_CHIP;
  d["version"] = MB_VERSION;
  d["mqtt"]["hasPass"] = getSecret("_mqtt").length() > 0;
  d["push"]["hasToken"] = getSecret("_push").length() > 0;
  String s; serializeJson(d, s);
  Lock l;
  snapConfig = s;
}

void publishSnapshot() {
  JsonDocument d;
  d["name"] = cfg.name;
  d["version"] = MB_VERSION;
  d["chip"] = MB_CHIP;
  d["ip"] = netIp();
  d["rssi"] = WiFi.RSSI();
  d["heap"] = ESP.getFreeHeap();
  d["uptime"] = millis() / 1000;
  d["setup"] = netInSetupMode();
  d["timeValid"] = timeValid();
  time_t t = time(nullptr);
  struct tm tm;
  localtime_r(&t, &tm);
  char b[24];
  strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
  d["time"] = b;
  d["brightness"] = cfg.brightness;
  if (tiltLevel() >= 0) { d["tilt"]["level"] = tiltLevel(); d["tilt"]["flipped"] = displayFlipped(); }
  JsonObject m = d["mqtt"].to<JsonObject>();
  m["configured"] = cfg.mqttHost.length() > 0;
  m["connected"] = mqttConnected();
  if (mqttLastError().length()) m["error"] = mqttLastError();
  m["since"] = mqttConnectedSince() ? (millis() - mqttConnectedSince()) / 1000 : 0;
  d["current"]["name"] = engineCurrentName();
  d["current"]["index"] = engineCurrentIndex();
  d["total"] = cards.size();
  d["applySeq"] = applySeq;
  d["cardsRev"] = cardsRev;
#if defined(ESP8266)
  d["reset"] = ESP.getResetReason();
  d["resetInfo"] = ESP.getResetInfo();        // exception cause / addresses after a crash
  if (lastCrash.length()) d["lastCrash"] = lastCrash;
  static uint32_t minHeap = 0xFFFFFFFF;
  minHeap = min<uint32_t>(minHeap, ESP.getFreeHeap());
  d["minHeap"] = minHeap;
#else
  d["reset"] = (int)esp_reset_reason();
#endif
  d["applyError"] = applyError;
  JsonArray arr = d["cards"].to<JsonArray>();
  for (auto &c : cards) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = c.id;
    o["display"] = glyphsToUtf8(formatCard(c, false));
    if (c.type == "json" || c.type == "mqtt") {
      o["ok"] = c.ok;
      if (c.err.length()) o["err"] = c.err;
      o["age"] = c.lastUpdate ? (millis() - c.lastUpdate) / 1000 : -1;
      JsonObject v = o["values"].to<JsonObject>();
      for (uint8_t i = 0; i < c.nPaths; i++) if (c.present[i]) v[c.keys[i]] = c.vals[i];
    }
  }
  String s; serializeJson(d, s);
  {
    Lock l;
    snapState = s;
  }
  static uint32_t lastMqttState = 0;
  if (millis() - lastMqttState > 60000 || lastMqttState == 0) {
    lastMqttState = millis();
    JsonDocument p;
    p["ip"] = netIp(); p["heap"] = ESP.getFreeHeap(); p["uptime"] = millis() / 1000;
    p["current"] = engineCurrentName(); p["version"] = MB_VERSION;
    String ps; serializeJson(p, ps);
    mqttPublishState(ps);
  }
}

static void applyConfig(const String &json) {
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  HwCfg hw = cfg.hw;
  String tz = cfg.tz, ntp = cfg.ntp, mh = cfg.mqttHost, mu = cfg.mqttUser;
  uint16_t mp = cfg.mqttPort;
  bool mt = cfg.mqttTls, mo = cfg.mqttOwn;
  configFromJson(d.as<JsonVariantConst>());
  saveConfig();
  if (hw.clk != cfg.hw.clk || hw.din != cfg.hw.din || hw.cs != cfg.hw.cs ||
      hw.devices != cfg.hw.devices || hw.orient != cfg.hw.orient) {
    displayReinit(cfg.hw.orient);
    engineNext(1);
  }
  if (tz != cfg.tz || ntp != cfg.ntp) {
#if defined(ESP8266)
    configTime(cfg.tz.c_str(), cfg.ntp.c_str());
#else
    configTzTime(cfg.tz.c_str(), cfg.ntp.c_str());
#endif
  }
  if (mh != cfg.mqttHost || mu != cfg.mqttUser || mp != cfg.mqttPort || mt != cfg.mqttTls || mo != cfg.mqttOwn)
    mqttBegin();
  displaySetBrightness(cfg.brightness);
  refreshConfigSnapshot();
}

void webLoop() {
  std::vector<Cmd> todo;
  { Lock l; todo.swap(cmds); }
  for (auto &c : todo) {
    switch (c.kind) {
      case C_NEXT: engineNext(1); break;
      case C_PREV: engineNext(-1); break;
      case C_PREVIEW: enginePreview(c.a); break;
      case C_MSG: {
        JsonDocument d;
        deserializeJson(d, c.a);
        engineMessage(msgFromJson(d.as<JsonVariantConst>()));
        break;
      }
      case C_CARDS: {
        String err;
#if defined(ESP8266)
        bool paused = mqttPauseTls();         // free the TLS buffers while two card lists are in RAM
        bool ok = applyCardsJson(c.a, err);
        if (paused) mqttResumeTls();
#else
        bool ok = applyCardsJson(c.a, err);
#endif
        applyError = ok ? "" : err;
        applySeq++;
        mqttResubscribe();
        engineNext(1);
        break;
      }
      case C_CONFIG: applyConfig(c.a); break;
      case C_BRIGHT:
        cfg.brightness = constrain(c.i, 0, 15);
        displaySetBrightness(cfg.brightness);
        saveConfig();
        refreshConfigSnapshot();
        break;
      case C_ORIENT: engineOrientTest(c.i); break;
      case C_SECRET: {
        JsonDocument d;
        deserializeJson(d, c.a);
        String n = d["name"].as<String>();
        setSecret(n, d["value"] | "");
        refreshSecretsSnapshot();
        refreshConfigSnapshot();
        if (n == "_mqtt") mqttBegin();
        break;
      }
      case C_TEST: requestTest(c.a); break;
      case C_SCAN: {
        int n = WiFi.scanComplete();
        if (n == -2) WiFi.scanNetworks(true);
        else if (n >= 0) {
          JsonDocument d;
          JsonArray a = d.to<JsonArray>();
          for (int i = 0; i < n && i < 20; i++) if (WiFi.SSID(i).length()) a.add(WiFi.SSID(i));
          WiFi.scanDelete();
          String s; serializeJson(d, s);
          Lock l;
          snapScan = s;
        }
        break;
      }
      case C_SETUP: {
        JsonDocument d;
        deserializeJson(d, c.a);
        JsonDocument cj;
        cj["name"] = d["name"] | "matrixbox";
        cj["wifi"]["ssid"] = d["ssid"] | "";
        configFromJson(cj.as<JsonVariantConst>());
        saveConfig();
        setSecret("_wifi", d["pass"] | "");
        setSecret("_admin", d["admin"] | "");
        rebootAt = true; rebootTime = millis() + 1500;
        break;
      }
      case C_REBOOT: rebootAt = true; rebootTime = millis() + 800; break;
      case C_FACTORY: factoryReset(); rebootAt = true; rebootTime = millis() + 800; break;
    }
  }
  if (rebootAt && millis() > rebootTime && restoreFs) {
    restoreFs = false;
    LittleFS.end();
    if (LittleFS.begin()) {
      for (int i = 0; i < 3; i++) {
        if (keptFiles[i].isEmpty()) continue;
        File f = LittleFS.open(KEEP_FILES[i], "w");
        if (f) { f.print(keptFiles[i]); f.close(); }
      }
      LittleFS.end();
    }
  }
  if (rebootAt && millis() > rebootTime) { showStatus("BYE"); delay(200); ESP.restart(); }

  static uint32_t snapAt = 0, frameAt = 0;
  if (millis() - frameAt > 200) {
    frameAt = millis();
    String f = displayFrameHex();
    Lock l;
    snapFrame = f;
  }
  if (millis() - snapAt > 1000) { snapAt = millis(); publishSnapshot(); }
  static bool first = true;
  if (first) { first = false; refreshConfigSnapshot(); refreshSecretsSnapshot(); }
}
