// MatrixBox — Wi-Fi (station / setup access point), mDNS, NTP + time zone, DS3231 RTC
// SPDX-License-Identifier: MIT
#include "app.h"
#include <DNSServer.h>
#include <Wire.h>
#include <RTClib.h>
#include <time.h>
#if defined(ESP8266)
  #include <ESP8266mDNS.h>
  #include <coredecls.h>
#else
  #include <ESPmDNS.h>
  #include <esp_sntp.h>
#endif

static DNSServer dns;
static bool setupMode = false;
static String apName;
static uint32_t nextSetupMsg = 0;
static RTC_DS3231 rtc;
static bool rtcOk = false;
static volatile bool ntpSynced = false;
static uint32_t rtcWrittenAt = 0;

bool netInSetupMode() { return setupMode; }

String netIp() {
  if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
  if (setupMode) return WiFi.softAPIP().toString();
  return "";
}

float rtcTemperature(bool &ok) {
  ok = rtcOk;
  return rtcOk ? rtc.getTemperature() : 0;
}

#if !defined(ESP8266)
static void onSntp(struct timeval *) { ntpSynced = true; }
#endif

static void startSetupAp() {
  WiFi.mode(WIFI_AP_STA);
  apName = "MatrixBox-" + String(chipId() & 0xFFFF, HEX);
  apName.toUpperCase();
  apName.replace("MATRIXBOX", "MatrixBox");
  WiFi.softAP(apName.c_str());
  dns.start(53, "*", WiFi.softAPIP());
  setupMode = true;
  Serial.printf("[net] setup AP %s at %s\n", apName.c_str(), WiFi.softAPIP().toString().c_str());
}

void netBegin() {
  // RTC first so the clock is right even without Wi-Fi
  if (cfg.hw.sda >= 0 && cfg.hw.scl >= 0) {
    Wire.begin(cfg.hw.sda, cfg.hw.scl);
    rtcOk = rtc.begin();
    if (rtcOk && !rtc.lostPower()) {
      struct timeval tv = {(time_t)rtc.now().unixtime(), 0};   // RTC keeps UTC
      settimeofday(&tv, nullptr);
    }
    Serial.printf("[rtc] DS3231 %s\n", rtcOk ? "found" : "not found");
  }

#if defined(ESP8266)
  settimeofday_cb([](bool fromSntp) { if (fromSntp) ntpSynced = true; });
  configTime(cfg.tz.c_str(), cfg.ntp.c_str());
#else
  sntp_set_time_sync_notification_cb(onSntp);
  configTzTime(cfg.tz.c_str(), cfg.ntp.c_str());
#endif

  String pass = getSecret("_wifi");
  if (cfg.ssid.isEmpty()) {
    startSetupAp();
  } else {
    WiFi.mode(WIFI_STA);
#if defined(ESP8266)
    WiFi.hostname(cfg.name);
#else
    WiFi.setHostname(cfg.name.c_str());
#endif
    WiFi.persistent(false);
    WiFi.begin(cfg.ssid.c_str(), pass.c_str());
    showStatus("WiFi");
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) { delay(100); yield(); }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("[net] connected, IP %s\n", WiFi.localIP().toString().c_str());
      Msg m;
      m.text = WiFi.localIP().toString();
      engineMessage(m);
    } else {
      Serial.println("[net] Wi-Fi failed, starting setup AP (station keeps retrying)");
      startSetupAp();
      WiFi.begin(cfg.ssid.c_str(), pass.c_str());
    }
  }
  if (MDNS.begin(cfg.name.c_str())) MDNS.addService("http", "tcp", 80);
}

void netLoop() {
  if (setupMode) {
    dns.processNextRequest();
    if (millis() >= nextSetupMsg) {
      Msg m;
      m.text = "SETUP  Wi-Fi: " + apName;
      engineMessage(m);
      nextSetupMsg = millis() + 20000;
    }
  }
#if defined(ESP8266)
  MDNS.update();
#endif
}

void rtcTick() {
  if (!rtcOk || !ntpSynced || !timeValid()) return;
  if (rtcWrittenAt && millis() - rtcWrittenAt < 3600000UL) return;
  rtc.adjust(DateTime((uint32_t)time(nullptr)));
  rtcWrittenAt = millis();
  Serial.println("[rtc] synced from NTP");
}
