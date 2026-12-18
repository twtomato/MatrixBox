// MatrixBox — shared types and module interfaces
// SPDX-License-Identifier: MIT
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #define MB_CHIP "ESP8266"
#else
  #include <WiFi.h>
  #if CONFIG_IDF_TARGET_ESP32C3
    #define MB_CHIP "ESP32-C3"
  #else
    #define MB_CHIP "ESP32"
  #endif
#endif

#ifndef MB_VERSION
#define MB_VERSION "dev"
#endif

// ---------------------------------------------------------------- limits
#if defined(ESP8266)
  constexpr uint8_t MAX_CARDS = 24;
  constexpr uint16_t MQTT_BUF = 1024;
#else
  constexpr uint8_t MAX_CARDS = 64;
  constexpr uint16_t MQTT_BUF = 2048;
#endif
constexpr uint8_t MAX_RULES = 8;
constexpr uint8_t MAX_PATHS = 4;
constexpr uint8_t MAX_MSGS = 8;
constexpr size_t TEXT_BUF = 200;

// ---------------------------------------------------------------- config
struct HwCfg {
#if defined(ESP8266)
  int8_t clk = 14, din = 13, cs = 15;   // reference kit (ESP-12 + 4x MAX7219)
  int8_t sda = 5, scl = 4;              // DS3231
#elif CONFIG_IDF_TARGET_ESP32C3
  int8_t clk = 4, din = 6, cs = 7;      // FSPI default SCK / MOSI / SS
  int8_t sda = 5, scl = 10;             // avoid strapping pins 2/8/9 (8 = on-board LED, 9 = BOOT)
#else
  int8_t clk = 18, din = 23, cs = 5;
  int8_t sda = 21, scl = 22;
#endif
  uint8_t devices = 4;
#if defined(ESP8266)
  uint8_t orient = 7;                   // 0..7 = MD_MAX72XX DR0CR0RR0_HW + n (7 = ICStation, reference kit)
#else
  uint8_t orient = 4;                   // FC-16: the common 4-in-1 module sold for ESP32 / ESP32-C3 builds
#endif
#if CONFIG_IDF_TARGET_ESP32C3
  int8_t button = 9;                    // on-board BOOT button; -1 = none
#else
  int8_t button = 0;                    // GPIO0 on the reference kit; -1 = none
#endif
#if defined(ESP8266)
  int8_t tilt = 16;                     // mercury tilt switch (reference kit GPIO16); -1 = none
#else
  int8_t tilt = -1;
#endif
  bool tiltInvert = false;              // false: pin HIGH = upside down (reference kit, measured)
};

struct Cfg {
  String name = "matrixbox";
  HwCfg hw;
  uint8_t brightness = 3;               // 0..15
  bool nightOn = false;
  uint16_t nightFrom = 22 * 60, nightTo = 7 * 60;
  uint8_t nightBrightness = 0;
  String tz = "CST-8";                  // POSIX TZ
  String tzName = "Asia/Taipei";
  String ntp = "pool.ntp.org";
  String ssid;
  String mqttHost;
  uint16_t mqttPort = 1883;
  bool mqttTls = false;
  String mqttUser;
  bool mqttOwn = true;                  // matrixbox/<name>/message + /state
};

// ---------------------------------------------------------------- cards
struct Card {
  String id, type, name;
  bool enabled = true;
  uint16_t duration = 6;                // seconds on screen
  String fxIn = "scroll_left", fxOut = "scroll_left";
  uint8_t speed = 40;                   // ms per animation frame
  uint8_t align = 1;                    // 0 left, 1 center, 2 right
  bool small = false;                   // small digits font
  String text, format, url, header, topic, style, target;
  String missing = "--";
  String keys[MAX_PATHS], paths[MAX_PATHS];
  uint8_t nPaths = 0;
  uint32_t refresh = 600, stale = 0;    // seconds
  float offset = 0;
  uint8_t days = 0x7F;                  // bit0 = Sunday
  int16_t from = -1, to = -1;           // minutes of day, -1 = always
  bool hasWhen = false;
  String whenField, whenOp, whenThen;   // then: show | blink | invert
  float whenV1 = 0, whenV2 = 0;
  // runtime
  String vals[MAX_PATHS];
  bool present[MAX_PATHS] = {false, false, false, false};
  uint32_t lastUpdate = 0, lastFetch = 0;
  bool everFetched = false, ok = false;
  String err;
};

struct Rule {
  String id, topic, path, op, value, text;
  bool enabled = true, high = true, blink = true;
  uint8_t repeat = 3;
};

struct Msg {
  String text;
  uint8_t repeat = 1;
  bool blink = false, high = false;
  uint16_t holdMs = 0;                  // 0 = default (2.5 s when it fits, no stop when it scrolls)
};

// Push message from JSON (HTTP body/query or MQTT). Numbers may arrive as strings (query params).
Msg msgFromJson(JsonVariantConst d);

// ---------------------------------------------------------------- globals
extern Cfg cfg;
extern std::vector<Card> cards;
extern std::vector<Rule> rules;

// ---------------------------------------------------------------- storage.cpp
bool storageBegin();
void loadConfig();
bool saveConfig();
void configToJson(JsonDocument &d);
void configFromJson(JsonVariantConst v);
bool loadCards();
extern String cardsRev;
extern String lastCrash;            // previous crash (ESP8266), empty if none
bool applyCardsJson(const String &json, String &err);   // parse+validate+save
String getSecret(const String &name);
void setSecret(const String &name, const String &value);
void secretsList(JsonArray out);
String expandSecrets(const String &s);
void factoryReset();

// ---------------------------------------------------------------- display.cpp
void displayBegin();
void displayReinit(uint8_t orient);
void displayLoop();
void displaySetBrightness(uint8_t b);
uint8_t displayWidth();
String displayFrameHex();
void displaySetFlip(bool flipped);     // rotate 180 degrees
bool displayFlipped();
int tiltLevel();                       // raw pin level, -1 = no tilt switch
void showStatus(const char *txt);       // immediate static text (boot, setup…)

// ---------------------------------------------------------------- engine.cpp
void engineBegin();
void engineLoop();
void engineNext(int dir);
void enginePreview(const String &id);
void engineMessage(const Msg &m);
void engineOrientTest(int8_t orient);   // -1 = stop
String engineCurrentName();
int engineCurrentIndex();
String formatCard(Card &c, bool forDisplay);
String glyphsToUtf8(const String &in);   // device glyph bytes -> valid UTF-8 for JSON
bool cardWhenTrue(Card &c);
float cardNumber(Card &c, const String &field, bool &okOut);
bool timeValid();

// ---------------------------------------------------------------- fetch.cpp
void fetchTick(bool allowBlocking);
void fetchCard(Card &c);
void requestTest(const String &cardJson);
String testResultJson();
bool extractPath(JsonVariantConst root, const String &path, String &out);
void addFilterPath(JsonDocument &filter, const String &path);

// ---------------------------------------------------------------- mqtt.cpp
void mqttBegin();
void mqttLoop();
void mqttResubscribe();
bool mqttConnected();
uint32_t mqttConnectedSince();
String mqttLastError();
bool mqttPauseTls();
void mqttResumeTls();
void mqttPublishState(const String &json);
bool topicMatches(const String &filter, const String &topic);

// ---------------------------------------------------------------- net.cpp
void netBegin();
void netLoop();
bool netInSetupMode();
String netIp();
void rtcTick();
float rtcTemperature(bool &ok);

// ---------------------------------------------------------------- web.cpp
void webBegin();
void webLoop();
void webSetBusy(bool busy);   // ESP8266: refuse web requests while a TLS handshake/fetch holds the heap
void publishSnapshot();                 // refresh cached /api/state JSON

// ---------------------------------------------------------------- button.cpp
void buttonBegin();
void buttonLoop();

// ---------------------------------------------------------------- util
inline int16_t hhmmToMin(const String &s) {
  if (s.length() < 4) return -1;
  int c = s.indexOf(':');
  if (c < 0) return -1;
  return s.substring(0, c).toInt() * 60 + s.substring(c + 1).toInt();
}
inline String minToHhmm(int16_t m) {
  if (m < 0) return "";
  char b[6];
  snprintf(b, sizeof b, "%02d:%02d", m / 60, m % 60);
  return b;
}
inline uint32_t chipId() {
#if defined(ESP8266)
  return ESP.getChipId();
#else
  return (uint32_t)ESP.getEfuseMac();
#endif
}
