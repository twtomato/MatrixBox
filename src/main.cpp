// MatrixBox — card-based LED matrix display for makers
// https://github.com/<owner>/matrixbox
// SPDX-License-Identifier: MIT
#include "app.h"

#if defined(ESP8266)
// Crash capture: the core calls this on exceptions, panics and abort (e.g. out of memory). Save the
// essentials in RTC memory (survives the restart) so /api/state can report them without a serial log.
extern "C" {
extern int umm_last_fail_alloc_size;
void custom_crash_callback(struct rst_info *ri, uint32_t, uint32_t) {
  uint32_t rec[8] = {0x4D42435Bu, ri->reason, ri->exccause, ri->epc1, ri->excvaddr,
                     (uint32_t)umm_last_fail_alloc_size, ESP.getFreeHeap(), ESP.getMaxFreeBlockSize()};
  ESP.rtcUserMemoryWrite(0, rec, sizeof rec);
}
}
String lastCrash;
static void readLastCrash() {
  uint32_t rec[8] = {0};
  ESP.rtcUserMemoryRead(0, rec, sizeof rec);
  if (rec[0] != 0x4D42435Bu) return;
  char b[160];
  snprintf(b, sizeof b, "reason %u exccause %u epc1 0x%08x excvaddr 0x%08x failAlloc %u heap %u block %u",
           (unsigned)rec[1], (unsigned)rec[2], (unsigned)rec[3], (unsigned)rec[4], (unsigned)rec[5],
           (unsigned)rec[6], (unsigned)rec[7]);
  lastCrash = b;
  rec[0] = 0;
  ESP.rtcUserMemoryWrite(0, rec, sizeof rec);
}
#else
String lastCrash;
static void readLastCrash() {}
#endif

void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.printf("\n\nMatrixBox %s on %s\n", MB_VERSION, MB_CHIP);
  readLastCrash();
  if (lastCrash.length()) Serial.printf("[crash] %s\n", lastCrash.c_str());
  storageBegin();
  loadConfig();
  displayBegin();
  showStatus("BOX");
  loadCards();
  engineBegin();
  buttonBegin();
  netBegin();
  webBegin();
  mqttBegin();
  Serial.printf("[boot] heap %u\n", (unsigned)ESP.getFreeHeap());
}

void loop() {
  netLoop();
  webLoop();
  mqttLoop();
  buttonLoop();
  engineLoop();
  rtcTick();
  yield();
}
