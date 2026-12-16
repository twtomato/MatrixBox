// MatrixBox — card playlist engine, text formatting, message queue
// SPDX-License-Identifier: MIT
#include "app.h"
#include <MD_Parola.h>
#include <time.h>

extern MD_Parola *P;

enum Phase { PH_IDLE, PH_ANIM, PH_CLOCK, PH_HOLD };
static Phase phase = PH_IDLE;
static int cur = -1;                     // index into cards, -1 = fallback clock / message
static char buf[TEXT_BUF];
static uint32_t clockUntil = 0;
static uint32_t holdUntil = 0;                // PH_HOLD: wide message shown still until then
static int lastSec = -1;
static bool blinking = false, blinkOn = true;
static uint32_t blinkAt = 0;
static std::vector<Msg> queue;
static Msg curMsg;
static bool playingMsg = false;
static uint8_t msgLeft = 0;
static String previewId;
static bool orientTesting = false;
static uint8_t appliedBrightness = 255;
static uint32_t brightnessCheckAt = 0;
static Card fallbackClock;
static Card *active = nullptr;

static const char *DOW[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *MON[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

bool timeValid() { return time(nullptr) > 1700000000; }

static bool localNow(struct tm &tm) {
  time_t t = time(nullptr);
  localtime_r(&t, &tm);
  return timeValid();
}

static textEffect_t fx(const String &s) {
  if (s == "print") return PA_PRINT;
  if (s == "none") return PA_NO_EFFECT;
  if (s == "scroll_right") return PA_SCROLL_RIGHT;
  if (s == "scroll_up") return PA_SCROLL_UP;
  if (s == "scroll_down") return PA_SCROLL_DOWN;
  if (s == "fade") return PA_FADE;
  if (s == "wipe") return PA_WIPE;
  if (s == "wipe_cursor") return PA_WIPE_CURSOR;
  if (s == "opening") return PA_OPENING;
  if (s == "closing") return PA_CLOSING;
  if (s == "slice") return PA_SLICE;
  if (s == "mesh") return PA_MESH;
  if (s == "blinds") return PA_BLINDS;
  if (s == "dissolve") return PA_DISSOLVE;
  if (s == "grow_up") return PA_GROW_UP;
  if (s == "grow_down") return PA_GROW_DOWN;
  if (s == "scan") return PA_SCAN_HORIZ;
  if (s == "random") return PA_RANDOM;
  return PA_SCROLL_LEFT;
}

// ------------------------------------------------------------------ formatting
static char iconChar(const String &name) {
  if (name == "heart") return (char)0x90;
  if (name == "btc") return (char)0x91;
  if (name == "deg") return (char)0x92;
  if (name == "bell") return (char)0x95;
  if (name == "up") return (char)0x96;
  if (name == "down") return (char)0x97;
  if (name == "drop") return (char)0x98;
  return '?';
}

static String groupThousands(const String &intPart) {
  String neg = intPart.startsWith("-") ? "-" : "";
  String d = neg.length() ? intPart.substring(1) : intPart;
  String out;
  int n = d.length();
  for (int i = 0; i < n; i++) {
    out += d[i];
    int left = n - 1 - i;
    if (left > 0 && left % 3 == 0) out += ',';
  }
  return neg + out;
}

static bool isNumeric(const String &s) {
  if (s.isEmpty()) return false;
  char *end;
  strtod(s.c_str(), &end);
  return *end == 0;
}

static String fmtValue(const String &raw, const String &spec) {
  if (spec.isEmpty() || !isNumeric(raw)) return raw;
  bool comma = spec.indexOf(',') >= 0;
  int dot = spec.indexOf('.');
  String num = raw;
  if (dot >= 0) {
    int decimals = spec.substring(dot + 1).toInt();
    char b[32];
    snprintf(b, sizeof b, "%.*f", decimals, strtod(raw.c_str(), nullptr));
    num = b;
  }
  if (comma) {
    int p = num.indexOf('.');
    String ip = p >= 0 ? num.substring(0, p) : num;
    String fp = p >= 0 ? num.substring(p) : "";
    num = groupThousands(ip) + fp;
  }
  return num;
}

// Replace {name[:spec]} using a resolver; {icon:x} handled here.
template <typename F>
static String applyTemplate(const String &tpl, F resolve) {
  String out;
  int i = 0, n = tpl.length();
  while (i < n) {
    char ch = tpl[i];
    if (ch == '{') {
      int e = tpl.indexOf('}', i);
      if (e > i) {
        String tok = tpl.substring(i + 1, e);
        int colon = tok.indexOf(':');
        String key = colon >= 0 ? tok.substring(0, colon) : tok;
        String spec = colon >= 0 ? tok.substring(colon + 1) : "";
        if (key == "icon") out += iconChar(spec);
        else out += resolve(key, spec);
        i = e + 1;
        continue;
      }
    }
    out += ch;
    i++;
  }
  return out;
}

static String toSmall(const String &s) {
  String o;
  for (char ch : s) {
    if (ch >= '0' && ch <= '9') o += (char)(0x80 + ch - '0');
    else if (ch == '-') o += (char)0x8A;
    else if (ch == '.') o += (char)0x8B;
    else if (ch == ',') o += (char)0x8C;
    else if (ch == ':') o += (char)0x8D;
    else if (ch == ' ') o += (char)0x8E;
    else if (ch == '%') o += (char)0x8F;
    else if (ch == (char)0x92) o += (char)0x99;   // degree: one dot next to small digits
    else if (ch == 'C') o += (char)0x9A;
    else o += ch;
  }
  return o;
}

static bool isStale(Card &c) {
  return c.stale > 0 && c.lastUpdate > 0 && millis() - c.lastUpdate > c.stale * 1000UL;
}

float cardNumber(Card &c, const String &field, bool &okOut) {
  okOut = false;
  if (c.type == "rtc_temp") {
    bool ok;
    float t = rtcTemperature(ok) + c.offset;
    okOut = ok;
    return t;
  }
  for (uint8_t i = 0; i < c.nPaths; i++) {
    if (c.keys[i] == field || (field == "value" && i == 0)) {
      if (!c.present[i] || isStale(c) || !isNumeric(c.vals[i])) return 0;
      okOut = true;
      return c.vals[i].toFloat();
    }
  }
  return 0;
}

bool cardWhenTrue(Card &c) {
  if (!c.hasWhen) return false;
  bool ok;
  float v = cardNumber(c, c.whenField, ok);
  if (!ok) return false;
  const String &op = c.whenOp;
  if (op == ">") return v > c.whenV1;
  if (op == "<") return v < c.whenV1;
  if (op == ">=") return v >= c.whenV1;
  if (op == "<=") return v <= c.whenV1;
  if (op == "==") return v == c.whenV1;
  if (op == "!=") return v != c.whenV1;
  if (op == "outside") return v < c.whenV1 || v > c.whenV2;
  if (op == "inside") return v >= c.whenV1 && v <= c.whenV2;
  return false;
}

static String formatDate(const String &f) {
  struct tm tm;
  if (!localNow(tm)) return "--";
  String s = f.length() ? f : String("MM-DD ddd");
  char b[8];
  snprintf(b, sizeof b, "%04d", tm.tm_year + 1900); s.replace("YYYY", b);
  snprintf(b, sizeof b, "%02d", tm.tm_year % 100);  s.replace("YY", b);
  s.replace("mmm", MON[tm.tm_mon]);
  s.replace("ddd", DOW[tm.tm_wday]);
  snprintf(b, sizeof b, "%02d", tm.tm_mon + 1);     s.replace("MM", b);
  snprintf(b, sizeof b, "%02d", tm.tm_mday);        s.replace("DD", b);
  return s;
}

static String formatCountdown(Card &c) {
  // target "YYYY-MM-DDTHH:MM" in local time
  struct tm t = {};
  if (sscanf(c.target.c_str(), "%d-%d-%dT%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min) < 3)
    return "?";
  t.tm_year -= 1900; t.tm_mon -= 1; t.tm_isdst = -1;
  long diff = (long)(mktime(&t) - time(nullptr));
  if (!timeValid()) return c.missing;
  if (diff < 0) diff = 0;
  long d = diff / 86400, h = diff % 86400 / 3600, m = diff % 3600 / 60, s = diff % 60;
  String tpl = c.format.length() ? c.format : String("{d}D {h}H");
  return applyTemplate(tpl, [&](const String &k, const String &) -> String {
    if (k == "d") return String(d);
    if (k == "h") return String(h);
    if (k == "m") return String(m);
    if (k == "s") return String(s);
    return "";
  });
}

String formatCard(Card &c, bool forDisplay) {
  String out;
  if (c.type == "clock") {
    struct tm tm;
    if (!localNow(tm)) return "--:--";
    char b[10];
    snprintf(b, sizeof b, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
    return b;
  } else if (c.type == "date") {
    out = formatDate(c.format);
  } else if (c.type == "text") {
    out = applyTemplate(c.text, [](const String &, const String &) { return String(); });
  } else if (c.type == "countdown") {
    out = formatCountdown(c);
  } else if (c.type == "rtc_temp") {
    bool ok;
    float t = rtcTemperature(ok) + c.offset;
    String tpl = c.format.length() ? c.format : String("{value:.1f}{icon:deg}C");
    out = applyTemplate(tpl, [&](const String &, const String &spec) {
      return ok ? fmtValue(String(t, 2), spec) : c.missing;
    });
  } else {   // json, mqtt
    bool stale = isStale(c);
    String tpl = c.format.length() ? c.format : (c.nPaths ? "{" + c.keys[0] + "}" : String("{value}"));
    out = applyTemplate(tpl, [&](const String &k, const String &spec) -> String {
      for (uint8_t i = 0; i < c.nPaths; i++) {
        if (c.keys[i] == k || (k == "value" && i == 0)) {
          if (!c.present[i]) return c.missing;
          if (stale) return c.missing + "?";
          return fmtValue(c.vals[i], spec);
        }
      }
      return "";
    });
  }
  return forDisplay && c.small ? toSmall(out) : out;
}

// ------------------------------------------------------------------ playback
static bool scheduleOk(Card &c) {
  struct tm tm;
  if (!localNow(tm)) return true;
  if (!(c.days & (1 << tm.tm_wday))) return false;
  if (c.from < 0 || c.to < 0) return true;
  int m = tm.tm_hour * 60 + tm.tm_min;
  return c.from <= c.to ? (m >= c.from && m < c.to) : (m >= c.from || m < c.to);
}

static bool eligible(Card &c) {
  if (!c.enabled || !scheduleOk(c)) return false;
  if (c.hasWhen && c.whenThen == "show" && !cardWhenTrue(c)) return false;
  return true;
}

static void playText(uint8_t align, uint16_t speed, uint32_t pauseMs, textEffect_t in, textEffect_t out, bool blink) {
  P->setCharSpacing(1);
  P->displayShutdown(false);
  textPosition_t a = align == 0 ? PA_LEFT : align == 2 ? PA_RIGHT : PA_CENTER;
  if (blink) { in = PA_PRINT; out = PA_NO_EFFECT; }
  if (P->getTextColumns(buf) > displayWidth()) {   // too wide: scroll through
    a = PA_LEFT; in = PA_SCROLL_LEFT; out = PA_SCROLL_LEFT; pauseMs = blink ? pauseMs : 0;
    if (blink) { in = PA_SCROLL_LEFT; }
  }
  P->displayClear();
  P->displayText(buf, a, speed, (uint16_t)min<uint32_t>(pauseMs, 65000), in, out);
  blinking = blink;
  blinkOn = true;
  blinkAt = millis() + 400;
  phase = PH_ANIM;
}

static void renderClock(Card &c) {
  struct tm tm;
  bool ok = localNow(tm);
  String s;
  if (c.style == "hhmm" || c.style == "12h") {
    int h = tm.tm_hour;
    if (c.style == "12h") { h %= 12; if (h == 0) h = 12; }
    char b[8];
    if (ok) snprintf(b, sizeof b, "%02d%c%02d", h, (tm.tm_sec % 2) ? ' ' : ':', tm.tm_min);
    else strcpy(b, "--:--");
    if (c.style == "12h" && ok && b[0] == '0') b[0] = ' ';
    s = b;
    P->setCharSpacing(1);
  } else {   // hhmm_ss: 4x7 HH:MM + small ss, 30 columns (centred):
             // 4+1+4 +1+1+1 (gap, colon, gap) +4+1+4 +2 +3+1+3 = 30
    const char G = (char)0x94, COL = (char)0x93;
    if (!ok) {
      s = "--:--";
      P->setCharSpacing(1);
    } else {
      auto big = [](int d) { return (char)(0xA0 + d); };
      s += big(tm.tm_hour / 10); s += G; s += big(tm.tm_hour % 10);
      s += G; s += COL; s += G;
      s += big(tm.tm_min / 10); s += G; s += big(tm.tm_min % 10); s += G; s += G;
      s += (char)(0x80 + tm.tm_sec / 10); s += G; s += (char)(0x80 + tm.tm_sec % 10);
      P->setCharSpacing(0);
    }
  }
  strlcpy(buf, s.c_str(), TEXT_BUF);
  P->displayText(buf, PA_CENTER, 0, 0, PA_PRINT, PA_NO_EFFECT);
  P->displayAnimate();
}

static void startCard(Card &c) {
  active = &c;
  P->setInvert(false);
  P->displayShutdown(false);
  bool cond = c.hasWhen && cardWhenTrue(c);
  if (c.type == "clock") {
    phase = PH_CLOCK;
    clockUntil = millis() + c.duration * 1000UL;
    lastSec = -1;
    blinking = false;
    return;
  }
  String s = formatCard(c, true);
  strlcpy(buf, s.c_str(), TEXT_BUF);
  if (cond && c.whenThen == "invert") P->setInvert(true);
  playText(c.align, c.speed, c.duration * 1000UL, fx(c.fxIn), fx(c.fxOut), cond && c.whenThen == "blink");
}

static void playMsgOnce() {
  // Parola ignores the pause for text wider than the display, so a wide message with a hold time
  // is shown still from its start (PH_HOLD) and then keeps scrolling through the rest of the text.
  // A PRINT + SCROLL_LEFT-out would only push the visible screen out and drop the rest, so instead
  // the normal scroll-in is fast-forwarded (speed 0, display off) until it matches the left-aligned
  // first screen, frozen there for the hold, and resumed at 35 ms/column.
  if (curMsg.holdMs && !curMsg.blink && P->getTextColumns(buf) > displayWidth()) {
    MD_MAX72XX *mx = P->getGraphicObject();
    const uint16_t w = displayWidth();
    uint8_t first[64];
    P->setCharSpacing(1);
    P->displayShutdown(true);
    P->displayClear();
    P->displayText(buf, PA_LEFT, 0, 0, PA_PRINT, PA_NO_EFFECT);
    P->displayAnimate();
    for (uint16_t c = 0; c < w && c < sizeof first; c++) first[c] = mx->getColumn(c);
    P->displayClear();
    P->displayText(buf, PA_LEFT, 0, 0, PA_SCROLL_LEFT, PA_SCROLL_LEFT);
    for (uint16_t i = 0; i < w + 16; i++) {
      P->displayAnimate();
      bool same = true;
      for (uint16_t c = 0; c < w && c < sizeof first && same; c++) same = mx->getColumn(c) == first[c];
      if (same && i > 0) break;
    }
    P->setSpeed(35);
    P->displayShutdown(false);
    blinking = false;
    holdUntil = millis() + curMsg.holdMs;
    phase = PH_HOLD;
    return;
  }
  playText(1, 35, curMsg.holdMs ? curMsg.holdMs : 2500, PA_SCROLL_LEFT, PA_SCROLL_LEFT, curMsg.blink);
}

static void startMsg() {
  curMsg = queue.front();
  queue.erase(queue.begin());
  playingMsg = true;
  msgLeft = max<uint8_t>(1, curMsg.repeat);
  active = nullptr;
  String s = applyTemplate(curMsg.text, [](const String &, const String &) { return String(); });
  strlcpy(buf, s.c_str(), TEXT_BUF);
  P->setInvert(false);
  playMsgOnce();
}

static void nextCard() {
  fetchTick(true);                            // blocking fetches only between cards
  if (!queue.empty()) { startMsg(); return; }
  int n = cards.size();
  if (previewId.length()) {
    for (int i = 0; i < n; i++) if (cards[i].id == previewId) { cur = i; break; }
    previewId = "";
    if (cur >= 0 && cur < n) { startCard(cards[cur]); return; }
  }
  for (int k = 1; k <= n; k++) {
    int i = ((cur < 0 ? -1 : cur) + k + n) % n;
    if (eligible(cards[i])) { cur = i; startCard(cards[i]); return; }
  }
  cur = -1;
  fallbackClock.type = "clock";
  fallbackClock.style = "hhmm_ss";
  fallbackClock.duration = 5;
  startCard(fallbackClock);
}

static void applyBrightness() {
  uint8_t want = cfg.brightness;
  struct tm tm;
  if (cfg.nightOn && localNow(tm)) {
    int m = tm.tm_hour * 60 + tm.tm_min;
    bool night = cfg.nightFrom <= cfg.nightTo ? (m >= cfg.nightFrom && m < cfg.nightTo)
                                               : (m >= cfg.nightFrom || m < cfg.nightTo);
    if (night) want = cfg.nightBrightness;
  }
  if (want != appliedBrightness) { displaySetBrightness(want); appliedBrightness = want; }
}

void engineBegin() { phase = PH_IDLE; cur = -1; }

void engineLoop() {
  if (!P || orientTesting) return;
  uint32_t now = millis();
  if (now >= brightnessCheckAt) { applyBrightness(); brightnessCheckAt = now + 1000; }

  if (!queue.empty() && queue.front().high && !(playingMsg && curMsg.high)) {
    P->displayReset();
    P->displayClear();
    startMsg();
    return;
  }

  switch (phase) {
    case PH_IDLE:
      nextCard();
      break;
    case PH_ANIM:
      if (blinking && now >= blinkAt) {
        blinkOn = !blinkOn;
        P->displayShutdown(!blinkOn);
        blinkAt = now + 400;
      }
      if (P->displayAnimate()) {
        P->displayShutdown(false);
        P->setInvert(false);
        if (playingMsg && --msgLeft > 0) {
          playMsgOnce();
        } else {
          playingMsg = false;
          phase = PH_IDLE;
        }
      }
      break;
    case PH_HOLD:                              // frozen mid-scroll; no displayAnimate() until the hold ends
      if (now >= holdUntil) phase = PH_ANIM;   // continue the same scroll: the rest of the text, then out
      break;
    case PH_CLOCK: {
      if (now >= clockUntil) { phase = PH_IDLE; break; }
      struct tm tm;
      localNow(tm);
      if (tm.tm_sec != lastSec) {
        lastSec = tm.tm_sec;
        if (active) renderClock(*active);
        fetchTick(true);                      // right after a tick there is ~1 s of slack
      }
      break;
    }
  }
}

void engineNext(int dir) {
  if (orientTesting) return;
  int n = cards.size();
  if (dir < 0 && n > 0) cur = ((cur < 0 ? 0 : cur) - 2 + 2 * n) % n;
  playingMsg = false;
  P->displayReset();
  P->displayClear();
  P->displayShutdown(false);
  phase = PH_IDLE;
}

void enginePreview(const String &id) {
  previewId = id;
  engineNext(1);
}

static float numOr(JsonVariantConst v, float def) {
  if (v.is<const char *>()) { String t = v.as<const char *>(); t.trim(); return t.length() ? t.toFloat() : def; }
  return v.is<float>() || v.is<int>() ? v.as<float>() : def;
}

Msg msgFromJson(JsonVariantConst d) {
  Msg m;
  m.text = d["text"].as<String>();
  m.repeat = constrain((int)numOr(d["repeat"], 1), 1, 50);
  m.holdMs = (uint16_t)(constrain(numOr(d["hold"], 0), 0.0f, 60.0f) * 1000);
  m.high = String(d["priority"] | "") == "high";
  m.blink = String(d["effect"] | "") == "blink";
  return m;
}

void engineMessage(const Msg &m) {
  if (queue.size() >= MAX_MSGS) queue.erase(queue.begin());
  if (m.high) queue.insert(queue.begin(), m);
  else queue.push_back(m);
}

void engineOrientTest(int8_t orient) {
  if (orient < 0) {
    orientTesting = false;
    displayReinit(cfg.hw.orient);
    appliedBrightness = 255;
    phase = PH_IDLE;
    return;
  }
  orientTesting = true;
  displayReinit(orient);
  char t[12];
  snprintf(t, sizeof t, "%d AB%c", orient + 1, (char)0x96);
  showStatus(t);
}

String engineCurrentName() {
  if (orientTesting) return "orientation test";
  if (playingMsg) return "message";
  if (cur >= 0 && cur < (int)cards.size()) return cards[cur].name;
  return "clock";
}

int engineCurrentIndex() { return playingMsg ? -1 : cur; }
