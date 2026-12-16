// MatrixBox — MQTT subscriber: mqtt cards, event rules, own message topic
// SPDX-License-Identifier: MIT
#include "app.h"
#include <PubSubClient.h>
#if defined(ESP8266)
  #include <WiFiClientSecureBearSSL.h>
  static BearSSL::WiFiClientSecure *tls = nullptr;
#else
  #include <WiFiClientSecure.h>
  static WiFiClientSecure *tls = nullptr;
#endif

static WiFiClient plain;
static PubSubClient mq;
static uint32_t nextTry = 0, since = 0;
static bool begun = false;
static String lastErr;

bool mqttConnected() { return begun && mq.connected(); }
String mqttLastError() { return lastErr; }
uint32_t mqttConnectedSince() { return since; }

static String ownTopic(const char *leaf) { return "matrixbox/" + cfg.name + "/" + leaf; }

bool topicMatches(const String &filter, const String &topic) {
  int fi = 0, ti = 0, fn = filter.length(), tn = topic.length();
  while (fi < fn) {
    int fe = filter.indexOf('/', fi); if (fe < 0) fe = fn;
    String lvl = filter.substring(fi, fe);
    if (lvl == "#") return true;
    if (ti > tn) return false;
    int te = topic.indexOf('/', ti); if (te < 0) te = tn;
    if (lvl != "+" && lvl != topic.substring(ti, te)) return false;
    fi = fe + 1; ti = te + 1;
  }
  return ti > tn;
}

static bool compare(const String &a, const String &op, const String &b) {
  char *e1, *e2;
  double x = strtod(a.c_str(), &e1), y = strtod(b.c_str(), &e2);
  bool num = a.length() && b.length() && *e1 == 0 && *e2 == 0;
  if (op == "exists") return a.length() > 0;
  if (!num) {
    if (op == "==") return a == b;
    if (op == "!=") return a != b;
    if (op == "contains") return a.indexOf(b) >= 0;
    return false;
  }
  if (op == "==") return x == y;
  if (op == "!=") return x != y;
  if (op == ">") return x > y;
  if (op == "<") return x < y;
  if (op == ">=") return x >= y;
  if (op == "<=") return x <= y;
  return false;
}

static void onMessage(char *topicC, uint8_t *payload, unsigned int len) {
  String topic(topicC);
  String raw;
  raw.reserve(len);
  for (unsigned i = 0; i < len; i++) raw += (char)payload[i];

  JsonDocument doc;
  bool isJson = !deserializeJson(doc, raw);

  if (cfg.mqttOwn && topic == ownTopic("message")) {
    Msg m;
    if (isJson && doc["text"].is<const char *>()) {
      m = msgFromJson(doc.as<JsonVariantConst>());
    } else {
      m.text = raw;
    }
    engineMessage(m);
    return;
  }

  for (auto &c : cards) {
    if (c.type != "mqtt" || c.topic.isEmpty() || !topicMatches(c.topic, topic)) continue;
    for (uint8_t i = 0; i < c.nPaths; i++) {
      if (c.paths[i].isEmpty()) { c.vals[i] = raw; c.present[i] = true; }
      else c.present[i] = isJson && extractPath(doc.as<JsonVariantConst>(), c.paths[i], c.vals[i]);
    }
    c.lastUpdate = millis();
    c.everFetched = true;
    c.ok = true;
    c.err = isJson || c.nPaths == 0 || c.paths[0].isEmpty() ? "" : "payload is not JSON";
  }

  for (auto &r : rules) {
    if (!r.enabled || r.topic.isEmpty() || !topicMatches(r.topic, topic)) continue;
    String v;
    bool have = r.path.isEmpty() ? (v = raw, true) : (isJson && extractPath(doc.as<JsonVariantConst>(), r.path, v));
    if (!have && r.op != "missing") continue;
    if (r.op == "missing" ? have : !compare(v, r.op, r.value)) continue;
    // {field} tokens in the message text come from the payload
    String text;
    int i = 0, n = r.text.length();
    while (i < n) {
      if (r.text[i] == '{' && !r.text.substring(i).startsWith("{icon:")) {
        int e = r.text.indexOf('}', i);
        if (e > i) {
          String f;
          if (isJson) extractPath(doc.as<JsonVariantConst>(), r.text.substring(i + 1, e), f);
          text += f;
          i = e + 1;
          continue;
        }
      }
      text += r.text[i++];
    }
    text.trim();
    Msg m;
    m.text = text;
    m.high = r.high;
    m.blink = r.blink;
    m.repeat = r.repeat;
    engineMessage(m);
    Serial.printf("[mqtt] rule %s fired: %s\n", r.id.c_str(), text.c_str());
  }
}

void mqttResubscribe() {
  if (!mqttConnected()) return;
  std::vector<String> done;
  auto sub = [&](const String &t) {
    if (t.isEmpty()) return;
    for (auto &d : done) if (d == t) return;
    done.push_back(t);
    mq.subscribe(t.c_str());
  };
  for (auto &c : cards) if (c.type == "mqtt" && c.enabled) sub(c.topic);
  for (auto &r : rules) if (r.enabled) sub(r.topic);
  if (cfg.mqttOwn) sub(ownTopic("message"));
}

void mqttBegin() {
  if (begun) { mq.disconnect(); begun = false; }
  if (cfg.mqttHost.isEmpty()) return;
  if (cfg.mqttTls) {
    if (!tls) {
#if defined(ESP8266)
      tls = new BearSSL::WiFiClientSecure;
#else
      tls = new WiFiClientSecure;
#endif
      tls->setInsecure();
    }
    mq.setClient(*tls);
  } else {
    mq.setClient(plain);
  }
  mq.setServer(cfg.mqttHost.c_str(), cfg.mqttPort);
  mq.setBufferSize(MQTT_BUF);
  mq.setKeepAlive(30);
  mq.setSocketTimeout(5);
  mq.setCallback(onMessage);
  begun = true;
  nextTry = 0;
}

void mqttLoop() {
  if (!begun || WiFi.status() != WL_CONNECTED) return;
  if (mq.connected()) { mq.loop(); return; }
  since = 0;
  if (millis() < nextTry) return;
  nextTry = millis() + 15000;
  String id = "matrixbox-" + cfg.name + "-" + String(chipId(), HEX);
  String pass = getSecret("_mqtt");
#if defined(ESP8266)
  uint32_t block = ESP.getMaxFreeBlockSize();
  if (tls && cfg.mqttTls) {
    // Size the receive buffer from what is actually free (same idea as fetch.cpp).
    // MQTT traffic is small; only the TLS handshake needs a large record.
    if (tls->probeMaxFragmentLength(cfg.mqttHost.c_str(), cfg.mqttPort, 1024)) tls->setBufferSizes(1024, 1024);
    else tls->setBufferSizes(block > 22000 ? 16384 : block > 12000 ? 8192 : 4096, 1024);
  }
#endif
#if defined(ESP8266)
  if (cfg.mqttTls) webSetBusy(true);    // the TLS handshake briefly leaves no heap for web requests
#endif
  bool ok = cfg.mqttUser.length()
              ? mq.connect(id.c_str(), cfg.mqttUser.c_str(), pass.c_str())
              : mq.connect(id.c_str());
#if defined(ESP8266)
  webSetBusy(false);
#endif
  Serial.printf("[mqtt] connect %s:%u -> %s (state %d, heap %u)\n", cfg.mqttHost.c_str(), cfg.mqttPort,
                ok ? "ok" : "fail", mq.state(), (unsigned)ESP.getFreeHeap());
  if (ok) { since = millis(); lastErr = ""; mqttResubscribe(); return; }
  lastErr = "state " + String(mq.state());
#if defined(ESP8266)
  if (tls && cfg.mqttTls) {
    char buf[64]; int e = tls->getLastSSLError(buf, sizeof(buf));
    if (e) lastErr += " tls " + String(e) + ": " + buf;
    lastErr += " block " + String(block);
  }
#endif
}

// Free the TLS session so an HTTPS fetch can use the heap (ESP8266). Returns true if paused.
bool mqttPauseTls() {
  if (!begun || !cfg.mqttTls || !mq.connected()) return false;
  mq.disconnect();                      // stop() frees the BearSSL buffers
  since = 0;
  return true;
}

void mqttResumeTls() { nextTry = 0; }  // reconnect on the next mqttLoop()

void mqttPublishState(const String &json) {
  if (mqttConnected() && cfg.mqttOwn) mq.publish(ownTopic("state").c_str(), json.c_str(), true);
}
