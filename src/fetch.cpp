// MatrixBox — HTTP(S) JSON fetcher with ArduinoJson filtering
// SPDX-License-Identifier: MIT
#include "app.h"
#if defined(ESP8266)
  #include <ESP8266HTTPClient.h>
  #include <WiFiClientSecureBearSSL.h>
#else
  #include <HTTPClient.h>
  #include <WiFiClientSecure.h>
#endif

static String pendingTest;            // card JSON waiting to be tested
static String testResult = "{}";
static bool testBusy = false;
static size_t rr = 0;                  // round-robin cursor

// "a.b[0].c" -> filter["a"]["b"][0]["c"] = true   (array index means "every element")
struct PathTok { bool index; String key; };

static std::vector<PathTok> tokenize(const String &path) {
  std::vector<PathTok> t;
  int i = 0, n = path.length();
  while (i < n) {
    if (path[i] == '[') {
      int e = path.indexOf(']', i);
      if (e < 0) break;
      t.push_back({true, path.substring(i + 1, e)});
      i = e + 1;
    } else {
      int e = i;
      while (e < n && path[e] != '.' && path[e] != '[') e++;
      t.push_back({false, path.substring(i, e)});
      i = e;
    }
    if (i < n && path[i] == '.') i++;
  }
  return t;
}

// Containers must be created explicitly: a MemberProxy that does not exist converts to a null
// JsonVariant, so walking with v = v[key] silently builds nothing.
void addFilterPath(JsonDocument &filter, const String &path) {
  std::vector<PathTok> t = tokenize(path);
  if (t.empty()) return;
  JsonVariant cur = filter.as<JsonVariant>();
  if (filter.isNull()) cur = t[0].index ? JsonVariant(filter.to<JsonArray>()) : JsonVariant(filter.to<JsonObject>());
  for (size_t k = 0; k < t.size(); k++) {
    bool last = k + 1 == t.size();
    bool nextIsIndex = !last && t[k + 1].index;
    if (t[k].index) {
      JsonArray arr = cur.as<JsonArray>();
      if (arr.isNull()) return;
      if (last) { if (arr.size() == 0) arr.add(true); return; }
      if (arr.size() == 0) {
        if (nextIsIndex) arr.add<JsonArray>(); else arr.add<JsonObject>();
      }
      cur = arr[0];
    } else {
      JsonObject obj = cur.as<JsonObject>();
      if (obj.isNull()) return;
      if (last) { obj[t[k].key] = true; return; }
      if (nextIsIndex) {
        JsonArray a = obj[t[k].key].is<JsonArray>() ? obj[t[k].key].as<JsonArray>() : obj[t[k].key].to<JsonArray>();
        cur = a;
      } else {
        JsonObject o = obj[t[k].key].is<JsonObject>() ? obj[t[k].key].as<JsonObject>() : obj[t[k].key].to<JsonObject>();
        cur = o;
      }
    }
  }
}

bool extractPath(JsonVariantConst root, const String &path, String &out) {
  JsonVariantConst v = root;
  int i = 0, n = path.length();
  while (i < n) {
    if (path[i] == '[') {
      int e = path.indexOf(']', i);
      if (e < 0) return false;
      v = v[path.substring(i + 1, e).toInt()];
      i = e + 1;
      if (i < n && path[i] == '.') i++;
    } else {
      int e = i;
      while (e < n && path[e] != '.' && path[e] != '[') e++;
      v = v[path.substring(i, e)];
      i = e;
      if (i < n && path[i] == '.') i++;
    }
    if (v.isNull()) return false;
  }
  if (v.isNull()) return false;
  if (v.is<const char *>()) out = v.as<const char *>();
  else if (v.is<bool>()) out = v.as<bool>() ? "true" : "false";
  else if (v.is<JsonObjectConst>() || v.is<JsonArrayConst>()) { out = ""; serializeJson(v, out); }
  else out = v.as<String>();
  return true;
}

// Runs one HTTP GET and fills c.vals. Blocking; call only between cards.
static void doFetchInner(Card &c, uint32_t &ms, int &code, size_t &bytes) {
  uint32_t t0 = millis();
  code = 0; bytes = 0;
  String url = expandSecrets(c.url);
  bool https = url.startsWith("https://");
  HTTPClient http;
  http.useHTTP10(true);                 // no chunked encoding -> stream straight into the parser
  http.setTimeout(6000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("MatrixBox/" MB_VERSION);
  bool began;
#if defined(ESP8266)
  std::unique_ptr<BearSSL::WiFiClientSecure> sc;
  WiFiClient plain;
  if (https) {
    sc.reset(new BearSSL::WiFiClientSecure);
    sc->setInsecure();
    String host = url.substring(8);
    int sl = host.indexOf('/');
    if (sl > 0) host = host.substring(0, sl);
    int pc = host.indexOf(':');
    uint16_t port = 443;
    if (pc > 0) { port = host.substring(pc + 1).toInt(); host = host.substring(0, pc); }
    // Servers without MFLN (e.g. Cloudflare) may send 16 KB TLS records; fall back to the largest
    // receive buffer the heap can hold. Small API responses usually fit in 8 KB records.
    uint32_t block = ESP.getMaxFreeBlockSize();
    if (sc->probeMaxFragmentLength(host, port, 1024)) sc->setBufferSizes(1024, 1024);
    // Leave ~8 KB for the web server: an HTTP request arriving during the fetch must not run out
    // of heap (that aborted and rebooted the box). BearSSL also needs ~10 KB besides the buffers.
    else sc->setBufferSizes(block > 46000 ? 16384 : block > 26000 ? 8192 : 4096, 512);
    began = http.begin(*sc, url);
  } else {
    began = http.begin(plain, url);
  }
#else
  WiFiClientSecure sc;
  WiFiClient plain;
  if (https) { sc.setInsecure(); began = http.begin(sc, url); }
  else began = http.begin(plain, url);
#endif
  if (!began) { c.err = "bad url"; c.ok = false; ms = millis() - t0; return; }
  if (c.header.length()) {
    int p = c.header.indexOf(':');
    if (p > 0) http.addHeader(c.header.substring(0, p), expandSecrets(c.header.substring(p + 1)).c_str());
  }
  code = http.GET();
  if (code != 200) {
    c.err = code > 0 ? "HTTP " + String(code) : http.errorToString(code);
#if defined(ESP8266)
    if (https && code < 0) {
      char e[64];
      int n = sc->getLastSSLError(e, sizeof e);
      c.err += " (tls " + String(n) + (n ? String(": ") + e : String()) + ", block " +
               String(ESP.getMaxFreeBlockSize()) + ")";
    }
#endif
    c.ok = false;
    http.end();
    ms = millis() - t0;
    return;
  }
  int len = http.getSize();
  bytes = len > 0 ? len : 0;
  JsonDocument filter, doc;
  for (uint8_t i = 0; i < c.nPaths; i++) addFilterPath(filter, c.paths[i]);
  DeserializationError e = c.nPaths
    ? deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter))
    : deserializeJson(doc, http.getStream());
  http.end();
  ms = millis() - t0;
  if (e) { c.err = String("JSON ") + e.c_str(); c.ok = false; return; }
  bool any = false;
  for (uint8_t i = 0; i < c.nPaths; i++) {
    c.present[i] = extractPath(doc.as<JsonVariantConst>(), c.paths[i], c.vals[i]);
    any |= c.present[i];
  }
  c.ok = any;
  c.err = any ? "" : "path not found";
  if (any) c.lastUpdate = millis();
  c.everFetched = true;
}

// ESP8266 has heap for one TLS session only. While an HTTPS card is fetched, MQTT-over-TLS is
// disconnected and reconnected on the next loop (a few seconds; at most one message is missed).
static void doFetch(Card &c, uint32_t &ms, int &code, size_t &bytes) {
#if defined(ESP8266)
  bool https = expandSecrets(c.url).startsWith("https://");
  if (https) webSetBusy(true);
  bool paused = https && mqttPauseTls();
  doFetchInner(c, ms, code, bytes);
  if (paused) mqttResumeTls();
  if (https) webSetBusy(false);
#else
  doFetchInner(c, ms, code, bytes);
#endif
}

void fetchCard(Card &c) {
  uint32_t ms; int code; size_t bytes;
  doFetch(c, ms, code, bytes);
  c.lastFetch = millis();
  Serial.printf("[fetch] %s -> %s (%u ms, heap %u)\n", c.name.c_str(), c.ok ? "ok" : c.err.c_str(),
                (unsigned)ms, (unsigned)ESP.getFreeHeap());
}

void requestTest(const String &cardJson) {
  pendingTest = cardJson;
  testBusy = true;
  testResult = "{\"busy\":true}";
}

String testResultJson() { return testResult; }

static void runTest() {
  JsonDocument in;
  JsonDocument out;
  if (deserializeJson(in, pendingTest)) {
    out["error"] = "bad card JSON";
  } else {
    // Reuse storage's parser through a one-card document.
    Card c;
    c.type = in["type"] | "json";
    c.url = in["url"] | "";
    c.header = in["header"] | "";
    c.format = in["format"] | "";
    c.missing = in["missing"] | "--";
    c.small = false;
    if (in["paths"].is<JsonObject>()) {
      for (JsonPair kv : in["paths"].as<JsonObject>()) {
        if (c.nPaths >= MAX_PATHS) break;
        c.keys[c.nPaths] = kv.key().c_str();
        c.paths[c.nPaths++] = kv.value().as<String>();
      }
    } else if (in["path"].is<const char *>()) {
      c.keys[0] = "value"; c.paths[0] = in["path"].as<String>(); c.nPaths = 1;
    }
    uint32_t ms; int code; size_t bytes;
    doFetch(c, ms, code, bytes);
    out["http"] = code;
    out["ms"] = ms;
    out["bytes"] = bytes;
    out["ok"] = c.ok;
    if (c.err.length()) out["error"] = c.err;
    JsonObject vals = out["values"].to<JsonObject>();
    for (uint8_t i = 0; i < c.nPaths; i++) vals[c.keys[i]] = c.present[i] ? c.vals[i] : String();
    out["display"] = glyphsToUtf8(formatCard(c, false));
    out["heap"] = ESP.getFreeHeap();
  }
  testResult = "";
  serializeJson(out, testResult);
  pendingTest = "";
  testBusy = false;
}

void fetchTick(bool allowBlocking) {
  if (!allowBlocking || WiFi.status() != WL_CONNECTED) return;
  if (testBusy) { runTest(); return; }
  size_t n = cards.size();
  for (size_t k = 0; k < n; k++) {
    Card &c = cards[(rr + k) % n];
    if (c.type != "json" || !c.enabled || c.url.isEmpty()) continue;
    bool due = !c.everFetched && c.lastFetch == 0
               ? true
               : millis() - c.lastFetch > (c.ok ? c.refresh * 1000UL : 60000UL);   // retry errors after 60 s
    if (due) {
      rr = (rr + k + 1) % n;
      fetchCard(c);
      return;                           // at most one fetch per call
    }
  }
}
