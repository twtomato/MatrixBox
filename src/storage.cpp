// MatrixBox — LittleFS storage: /config.json, /cards.json, /secrets.json
// SPDX-License-Identifier: MIT
#include "app.h"
#include <LittleFS.h>

Cfg cfg;
std::vector<Card> cards;
std::vector<Rule> rules;

static JsonDocument secrets;   // flat object; names starting with '_' are system secrets

static bool readJson(const char *path, JsonDocument &doc) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  if (e) Serial.printf("[fs] %s: %s\n", path, e.c_str());
  return !e;
}

// ESP32's LittleFS logs an [E] line when removing a file that is not there (first save, factory reset).
static void removeIfExists(const char *path) {
  if (LittleFS.exists(path)) LittleFS.remove(path);
}

static bool writeJson(const char *path, const JsonDocument &doc) {
  String tmp = String(path) + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  serializeJson(doc, f);
  f.close();
  removeIfExists(path);
  return LittleFS.rename(tmp, path);
}

bool storageBegin() {
#if defined(ESP8266)
  bool ok = LittleFS.begin();
#else
  bool ok = LittleFS.begin(true);
#endif
  if (!ok) Serial.println("[fs] mount failed");
  readJson("/secrets.json", secrets);
  if (!secrets.is<JsonObject>()) secrets.to<JsonObject>();
  return ok;
}

// ------------------------------------------------------------------ config
void configToJson(JsonDocument &d) {
  d["name"] = cfg.name;
  JsonObject hw = d["hw"].to<JsonObject>();
  hw["clk"] = cfg.hw.clk; hw["din"] = cfg.hw.din; hw["cs"] = cfg.hw.cs;
  hw["devices"] = cfg.hw.devices; hw["orient"] = cfg.hw.orient;
  hw["sda"] = cfg.hw.sda; hw["scl"] = cfg.hw.scl; hw["button"] = cfg.hw.button;
  hw["tilt"] = cfg.hw.tilt; hw["tiltInvert"] = cfg.hw.tiltInvert;
  d["brightness"] = cfg.brightness;
  JsonObject n = d["night"].to<JsonObject>();
  n["on"] = cfg.nightOn; n["from"] = minToHhmm(cfg.nightFrom); n["to"] = minToHhmm(cfg.nightTo);
  n["brightness"] = cfg.nightBrightness;
  JsonObject t = d["time"].to<JsonObject>();
  t["tz"] = cfg.tz; t["tzName"] = cfg.tzName; t["ntp"] = cfg.ntp;
  d["wifi"]["ssid"] = cfg.ssid;
  JsonObject m = d["mqtt"].to<JsonObject>();
  m["host"] = cfg.mqttHost; m["port"] = cfg.mqttPort; m["tls"] = cfg.mqttTls;
  m["user"] = cfg.mqttUser; m["own"] = cfg.mqttOwn;
}

void configFromJson(JsonVariantConst d) {
  if (d["name"].is<const char *>()) {
    String n = d["name"].as<String>();
    n.toLowerCase();
    String clean;
    for (char ch : n) if (isalnum((unsigned char)ch) || ch == '-') clean += ch;
    if (clean.length()) cfg.name = clean;
  }
  JsonVariantConst hw = d["hw"];
  if (!hw.isNull()) {
    cfg.hw.clk = hw["clk"] | cfg.hw.clk;   cfg.hw.din = hw["din"] | cfg.hw.din;
    cfg.hw.cs = hw["cs"] | cfg.hw.cs;
    cfg.hw.devices = constrain((int)(hw["devices"] | cfg.hw.devices), 1, 16);
    cfg.hw.orient = constrain((int)(hw["orient"] | cfg.hw.orient), 0, 7);
    cfg.hw.sda = hw["sda"] | cfg.hw.sda;   cfg.hw.scl = hw["scl"] | cfg.hw.scl;
    cfg.hw.button = hw["button"] | cfg.hw.button;
    cfg.hw.tilt = hw["tilt"] | cfg.hw.tilt;
    cfg.hw.tiltInvert = hw["tiltInvert"] | cfg.hw.tiltInvert;
  }
  if (!d["brightness"].isNull()) cfg.brightness = constrain((int)d["brightness"], 0, 15);
  JsonVariantConst n = d["night"];
  if (!n.isNull()) {
    cfg.nightOn = n["on"] | cfg.nightOn;
    if (n["from"].is<const char *>()) cfg.nightFrom = max<int16_t>(0, hhmmToMin(n["from"].as<String>()));
    if (n["to"].is<const char *>()) cfg.nightTo = max<int16_t>(0, hhmmToMin(n["to"].as<String>()));
    cfg.nightBrightness = constrain((int)(n["brightness"] | cfg.nightBrightness), 0, 15);
  }
  JsonVariantConst t = d["time"];
  if (!t.isNull()) {
    if (t["tz"].is<const char *>()) cfg.tz = t["tz"].as<String>();
    if (t["tzName"].is<const char *>()) cfg.tzName = t["tzName"].as<String>();
    if (t["ntp"].is<const char *>()) cfg.ntp = t["ntp"].as<String>();
  }
  if (d["wifi"]["ssid"].is<const char *>()) cfg.ssid = d["wifi"]["ssid"].as<String>();
  JsonVariantConst m = d["mqtt"];
  if (!m.isNull()) {
    if (m["host"].is<const char *>()) cfg.mqttHost = m["host"].as<String>();
    cfg.mqttPort = m["port"] | cfg.mqttPort;
    cfg.mqttTls = m["tls"] | cfg.mqttTls;
    if (m["user"].is<const char *>()) cfg.mqttUser = m["user"].as<String>();
    cfg.mqttOwn = m["own"] | cfg.mqttOwn;
  }
}

void loadConfig() {
  JsonDocument d;
  if (readJson("/config.json", d)) configFromJson(d.as<JsonVariantConst>());
}

bool saveConfig() {
  JsonDocument d;
  configToJson(d);
  return writeJson("/config.json", d);
}

// ------------------------------------------------------------------ cards
static uint8_t daysFromJson(JsonVariantConst v) {
  if (v.is<int>()) return (uint8_t)v.as<int>();
  if (v.is<JsonArrayConst>()) {
    uint8_t m = 0;
    for (JsonVariantConst x : v.as<JsonArrayConst>()) m |= 1 << constrain(x.as<int>(), 0, 6);
    return m ? m : 0x7F;
  }
  return 0x7F;
}

static void cardFromJson(Card &c, JsonVariantConst j) {
  c.id = j["id"] | String(String("c") + String(random(100000)));
  c.type = j["type"] | "text";
  c.name = j["name"] | c.type;
  c.enabled = j["enabled"] | true;
  c.duration = constrain((int)(j["duration_s"] | 6), 1, 3600);
  c.fxIn = j["effect_in"] | "scroll_left";
  c.fxOut = j["effect_out"] | c.fxIn;
  c.speed = constrain((int)(j["speed"] | 40), 5, 250);
  String al = j["align"] | "center";
  c.align = al == "left" ? 0 : al == "right" ? 2 : 1;
  c.small = String(j["font"] | "") == "small";
  c.text = j["text"] | "";
  c.format = j["format"] | "";
  c.url = j["url"] | "";
  c.header = j["header"] | "";
  c.topic = j["topic"] | "";
  c.style = j["style"] | "";
  c.target = j["target"] | "";
  c.missing = j["missing"] | "--";
  c.refresh = constrain((long)(j["refresh_s"] | 600), 10L, 86400L);
  c.stale = j["stale_s"] | 0;
  c.offset = j["offset"] | 0.0f;
  c.nPaths = 0;
  if (j["paths"].is<JsonObjectConst>()) {
    for (JsonPairConst kv : j["paths"].as<JsonObjectConst>()) {
      if (c.nPaths >= MAX_PATHS) break;
      c.keys[c.nPaths] = kv.key().c_str();
      c.paths[c.nPaths++] = kv.value().as<String>();
    }
  } else if (j["path"].is<const char *>()) {
    c.keys[0] = "value";
    c.paths[0] = j["path"].as<String>();
    c.nPaths = 1;
  }
  if (c.type == "mqtt" && c.nPaths == 0) {   // whole payload as {value}
    c.keys[0] = "value"; c.paths[0] = ""; c.nPaths = 1;
  }
  JsonVariantConst s = j["schedule"];
  c.days = s.isNull() ? 0x7F : daysFromJson(s["days"]);
  c.from = s["from"].is<const char *>() ? hhmmToMin(s["from"].as<String>()) : -1;
  c.to = s["to"].is<const char *>() ? hhmmToMin(s["to"].as<String>()) : -1;
  JsonVariantConst w = j["when"];
  c.hasWhen = w["op"].is<const char *>();
  if (c.hasWhen) {
    c.whenField = w["field"] | (c.nPaths ? c.keys[0] : String("value"));
    c.whenOp = w["op"].as<String>();
    c.whenThen = w["then"] | "show";
    if (w["value"].is<JsonArrayConst>()) {
      c.whenV1 = w["value"][0] | 0.0f;
      c.whenV2 = w["value"][1] | 0.0f;
    } else {
      c.whenV1 = w["value"] | 0.0f;
    }
  }
}

static void ruleFromJson(Rule &r, JsonVariantConst j) {
  r.id = j["id"] | "r";
  r.enabled = j["enabled"] | true;
  r.topic = j["topic"] | "";
  r.path = j["match"]["path"] | "";
  r.op = j["match"]["op"] | "==";
  r.value = j["match"]["value"].as<String>();
  r.text = j["message"]["text"] | "ALERT";
  r.high = String(j["message"]["priority"] | "high") == "high";
  r.blink = String(j["message"]["effect"] | "blink") == "blink";
  r.repeat = constrain((int)(j["message"]["repeat"] | 3), 1, 50);
}

static String validateDoc(JsonDocument &d) {
  if (!d["cards"].is<JsonArray>()) return "cards must be an array";
  if (d["cards"].size() > MAX_CARDS) return "too many cards (max " + String(MAX_CARDS) + ")";
  if (d["rules"].size() > MAX_RULES) return "too many rules (max " + String(MAX_RULES) + ")";
  return "";
}

static void applyDoc(JsonDocument &d) {
  std::vector<Card> old;
  old.swap(cards);
  for (JsonVariantConst j : d["cards"].as<JsonArrayConst>()) {
    Card c;
    cardFromJson(c, j);
    for (auto &o : old) {           // keep cached values when the data source is unchanged
      if (o.id == c.id && o.url == c.url && o.topic == c.topic && o.nPaths == c.nPaths) {
        for (uint8_t i = 0; i < MAX_PATHS; i++) { c.vals[i] = o.vals[i]; c.present[i] = o.present[i]; }
        c.lastUpdate = o.lastUpdate; c.lastFetch = o.lastFetch;
        c.everFetched = o.everFetched; c.ok = o.ok; c.err = o.err;
      }
    }
    cards.push_back(c);
  }
  rules.clear();
  for (JsonVariantConst j : d["rules"].as<JsonArrayConst>()) {
    Rule r;
    ruleFromJson(r, j);
    rules.push_back(r);
  }
}

static const char DEFAULT_CARDS[] = R"({"matrixbox":1,"cards":[
{"id":"clock","type":"clock","name":"Clock","style":"hhmm_ss","duration_s":15},
{"id":"date","type":"date","name":"Date","format":"MM-DD ddd","duration_s":4,"effect_in":"scroll_up","effect_out":"scroll_up"},
{"id":"hello","type":"text","name":"Hello","text":"MatrixBox","duration_s":3}
],"rules":[]})";

// Revision of the stored card list. A client that sends {"base": <rev it loaded>} is refused when
// someone else saved in between, so a stale phone page cannot overwrite newer cards.
String cardsRev;
static String newRev() { char b[9]; snprintf(b, sizeof b, "%08x", (unsigned)((uint32_t)random(0x7FFFFFFF) ^ millis())); return b; }

bool loadCards() {
  JsonDocument d;
  if (!readJson("/cards.json", d) || !validateDoc(d).isEmpty()) {
    d.clear();
    deserializeJson(d, DEFAULT_CARDS);
  }
  cardsRev = d["rev"] | "";
  if (cardsRev.isEmpty()) {                   // older file or defaults: stamp a revision
    cardsRev = newRev();
    d["rev"] = cardsRev;
    writeJson("/cards.json", d);
  }
  applyDoc(d);
  return true;
}

bool applyCardsJson(const String &json, String &err) {
  JsonDocument d;
  DeserializationError e = deserializeJson(d, json);
  if (e) { err = String("JSON: ") + e.c_str(); return false; }
  err = validateDoc(d);
  if (!err.isEmpty()) return false;
  if (d["base"].is<const char *>() && d["base"].as<String>() != cardsRev) { err = "conflict"; return false; }
  d.remove("base");
  d["matrixbox"] = 1;
  String rev = newRev();
  d["rev"] = rev;
  if (!writeJson("/cards.json", d)) { err = "write failed"; return false; }
  cardsRev = rev;
  applyDoc(d);
  return true;
}

// ------------------------------------------------------------------ secrets
String getSecret(const String &name) {
  return secrets[name] | "";
}

void setSecret(const String &name, const String &value) {
  if (value.isEmpty()) secrets.remove(name);
  else secrets[name] = value;
  writeJson("/secrets.json", secrets);
}

void secretsList(JsonArray out) {
  for (JsonPair kv : secrets.as<JsonObject>()) {
    String k = kv.key().c_str();
    if (k.startsWith("_")) continue;
    String v = kv.value().as<String>();
    JsonObject o = out.add<JsonObject>();
    o["name"] = k;
    o["hint"] = v.length() > 4 ? "****" + v.substring(v.length() - 4) : String("****");
  }
}

String expandSecrets(const String &s) {
  String out = s;
  int p;
  while ((p = out.indexOf("{secret:")) >= 0) {
    int e = out.indexOf('}', p);
    if (e < 0) break;
    String name = out.substring(p + 8, e);
    out = out.substring(0, p) + getSecret(name) + out.substring(e + 1);
  }
  return out;
}

void factoryReset() {
  removeIfExists("/config.json");
  removeIfExists("/cards.json");
  removeIfExists("/secrets.json");
}
