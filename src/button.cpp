// MatrixBox — one-button control (GPIO0 on the reference kit)
// short: next card · hold 2 s: show IP · hold 10 s: forget Wi-Fi and restart in setup mode
// Also the mercury tilt switch: turn the box over and the display rotates 180 degrees.
// SPDX-License-Identifier: MIT
#include "app.h"

static int8_t pin = -1;
static bool down = false, ipShown = false, resetArmed = false;
static uint32_t downAt = 0, lastChange = 0;

static int8_t tiltPin = -1;
static int lastLevel = -1;
static uint32_t levelSince = 0, tiltReadAt = 0;
static const uint32_t TILT_STABLE_MS = 800;   // mercury switches bounce while moving

int tiltLevel() { return tiltPin < 0 ? -1 : lastLevel; }

static bool levelMeansFlipped(int level) { return (level == HIGH) != cfg.hw.tiltInvert; }

static void tiltLoop() {
  if (tiltPin < 0) return;
  uint32_t now = millis();
  if (now < tiltReadAt) return;
  tiltReadAt = now + 50;
  int level = digitalRead(tiltPin);
  if (level != lastLevel) { lastLevel = level; levelSince = now; return; }
  if (now - levelSince >= TILT_STABLE_MS) displaySetFlip(levelMeansFlipped(level));
}

void buttonBegin() {
  pin = cfg.hw.button;
  if (pin >= 0) pinMode(pin, INPUT_PULLUP);
  tiltPin = cfg.hw.tilt;
  if (tiltPin >= 0) {
#if defined(ESP8266)
    pinMode(tiltPin, tiltPin == 16 ? INPUT : INPUT_PULLUP);   // GPIO16 has no pull-up; the kit has one
#else
    pinMode(tiltPin, INPUT_PULLUP);
#endif
    lastLevel = digitalRead(tiltPin);
    levelSince = millis();
    displaySetFlip(levelMeansFlipped(lastLevel));   // right orientation from the first frame
  }
}

void buttonLoop() {
  tiltLoop();
  if (pin < 0) return;
  bool pressed = digitalRead(pin) == LOW;
  uint32_t now = millis();
  if (pressed != down && now - lastChange > 30) {
    lastChange = now;
    down = pressed;
    if (down) { downAt = now; ipShown = false; resetArmed = false; }
    else {
      uint32_t held = now - downAt;
      if (resetArmed) {
        JsonDocument d;
        d["wifi"]["ssid"] = "";
        configFromJson(d.as<JsonVariantConst>());
        cfg.ssid = "";
        saveConfig();
        setSecret("_wifi", "");
        setSecret("_admin", "");
        showStatus("RESET");
        delay(800);
        ESP.restart();
      } else if (held < 1500) {
        engineNext(1);
      }
    }
  }
  if (down) {
    uint32_t held = now - downAt;
    if (held > 2000 && !ipShown) {
      ipShown = true;
      Msg m;
      m.text = netIp().length() ? netIp() : String("NO WIFI");
      m.high = true;
      engineMessage(m);
    }
    if (held > 10000 && !resetArmed) {
      resetArmed = true;
      showStatus("RESET?");          // release now to confirm
    }
  }
}
