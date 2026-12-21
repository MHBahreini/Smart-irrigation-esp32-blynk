/*
 * ============================================================
 *        کنترلر آبیاری هوشمند - ESP32 + Blynk (نسخه بازسازی‌شده)
 * ============================================================
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <BlynkSimpleEsp32.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include "secrets.h"

// ===== تنظیمات هات‌اسپات (از secrets.h) =====
const char* STA_SSID_VAL     = STA_SSID;
const char* STA_PASSWORD_VAL = STA_PASSWORD;
const char* AP_SSID_VAL      = AP_SSID;
const char* AP_PASSWORD_VAL  = AP_PASSWORD;

// ===== اشیاء =====
WebServer server(80);
Preferences preferences;
BlynkTimer blynkTimer;

// ===== پین‌ها =====
const int sensorPins[4] = {34, 35, 32, 33};
const int relayPins[4]  = {25, 26, 27, 14};
const int mainValvePin  = 15;

// ===== کالیبراسیون =====
int dryValues[4] = {3000, 3000, 3000, 3000};
int wetValues[4] = {1200, 1200, 1200, 1200};
int dryThreshold = 30;
int wetThreshold = 90;

// ===== زمان حداکثر هر زون (دقیقه) =====
int maxWateringMinutes[4] = {60, 60, 60, 60};

// ===== حالت =====
bool autoMode = true;
bool relayState[4] = {false, false, false, false};
bool dataSending = true;
bool waitingForApproval = false;
bool cycleComplete = false;

// ===== شیر اصلی =====
bool mainValveStatus = false;
bool mainValveWasOpenBefore = false;

// ===== تایمر و آلارم =====
unsigned long relayStartTime[4] = {0, 0, 0, 0};
unsigned long lastWateringDuration[4] = {0, 0, 0, 0};
bool alarmActive[4] = {false, false, false, false};

// ===== آبیاری ترتیبی =====
int autoSequenceZone = -1;
bool autoWateringActive = false;
bool irrigationDone = false;
unsigned long doneTime = 0;

// ===== حفاظت حرارتی =====
const float TEMP_WARNING = 70.0;
const float TEMP_CRITICAL = 80.0;
const float TEMP_SHUTDOWN = 90.0;
bool thermalWarning = false;
bool thermalCritical = false;
unsigned long thermalWarningTime = 0;

// ===== توابع کمکی NVS =====
void prefsPutString(const char* key, const String& value) {
  preferences.begin("irrigation", false);
  preferences.putString(key, value);
  preferences.end();
}

String prefsGetString(const char* key, const String& defaultVal = "") {
  preferences.begin("irrigation", true);
  String val = preferences.getString(key, defaultVal);
  preferences.end();
  return val;
}

void prefsPutULong(const char* key, unsigned long value) {
  preferences.begin("irrigation", false);
  preferences.putULong(key, value);
  preferences.end();
}

// ===== توابع کمکی =====
int readAverageADC(int pin) {
  long sum = 0;
  for (int i = 0; i < 10; i++) {
    sum += analogRead(pin);
    delay(2);
  }
  return sum / 10;
}

int adcToPercent(int adcValue, int index) {
  int percent = map(adcValue, dryValues[index], wetValues[index], 0, 100);
  return constrain(percent, 0, 100);
}

String formatTime(unsigned long seconds) {
  unsigned long h = seconds / 3600;
  unsigned long m = (seconds % 3600) / 60;
  unsigned long s = seconds % 60;
  String r = "";
  if (h > 0) { if (h < 10) r += "0"; r += String(h); r += ":"; }
  if (m < 10) r += "0";
  r += String(m);
  r += ":";
  if (s < 10) r += "0";
  r += String(s);
  return r;
}

// ===== توابع شیر اصلی =====
void openMainValve() {
  mainValveStatus = true;
  digitalWrite(mainValvePin, HIGH);
  Blynk.virtualWrite(V13, 1);
  Serial.println("Main Valve: OPEN");
}

void closeMainValve() {
  mainValveStatus = false;
  digitalWrite(mainValvePin, LOW);
  Blynk.virtualWrite(V13, 0);
  Serial.println("Main Valve: CLOSED");
}

// ===== کنترل رله =====
void setRelay(int index, bool state) {
  if (index < 0 || index >= 4) return;

  if (!state && relayState[index] && relayStartTime[index] > 0) {
    lastWateringDuration[index] = (millis() - relayStartTime[index]) / 1000;
    prefsPutULong(("lastDur" + String(index)).c_str(), lastWateringDuration[index]);
  }

  digitalWrite(relayPins[index], state ? LOW : HIGH);
  relayState[index] = state;

  if (state) {
    relayStartTime[index] = millis();
    alarmActive[index] = false;
  } else {
    relayStartTime[index] = 0;
  }

  Blynk.virtualWrite(V5 + index, state ? 1 : 0);
}

bool zoneNeedsWater(int zone) {
  if (zone < 0 || zone >= 4 || alarmActive[zone]) return false;
  int adcValue = readAverageADC(sensorPins[zone]);
  int percent = adcToPercent(adcValue, zone);
  return (percent < dryThreshold);
}

bool anyZoneNeedsWater() {
  for (int i = 0; i < 4; i++) if (zoneNeedsWater(i)) return true;
  return false;
}

bool isAlarmActive() {
  for (int i = 0; i < 4; i++) if (alarmActive[i]) return true;
  return false;
}

int countActiveRelays() {
  int c = 0;
  for (int i = 0; i < 4; i++) if (relayState[i]) c++;
  return c;
}

// ===== شروع آبیاری =====
void startWatering() {
  mainValveWasOpenBefore = mainValveStatus;
  if (!mainValveStatus) {
    openMainValve();
    Serial.println("Main valve opened (was closed)");
  } else {
    Serial.println("Main valve already open, leaving it");
  }
  irrigationDone = false;
  Blynk.virtualWrite(V12, 0);
}

// ===== پایان آبیاری =====
void finishWatering() {
  for (int i = 0; i < 4; i++) setRelay(i, false);
  autoWateringActive = false;
  irrigationDone = true;
  doneTime = millis();
  waitingForApproval = false;

  if (!mainValveWasOpenBefore) {
    closeMainValve();
    Serial.println("Main valve closed (was closed before)");
  } else {
    Serial.println("Main valve left open (was open before)");
  }
  Blynk.virtualWrite(V12, 1);
}

// ===== شروع زون بعدی =====
void startNextZone() {
  autoSequenceZone++;

  if (autoSequenceZone >= 4) {
    finishWatering();
    cycleComplete = true;
    Serial.println("Auto: All zones checked. Cycle complete.");
    return;
  }

  int adcValue = readAverageADC(sensorPins[autoSequenceZone]);
  int percent = adcToPercent(adcValue, autoSequenceZone);

  if (percent < dryThreshold && !alarmActive[autoSequenceZone]) {
    if (!mainValveStatus) openMainValve();
    setRelay(autoSequenceZone, true);
    autoWateringActive = true;
    Serial.println("Auto: Zone " + String(autoSequenceZone + 1) + " needs water -> OPEN");
  } else {
    Serial.println("Auto: Zone " + String(autoSequenceZone + 1) + " does not need water -> skip");
    startNextZone();
  }
}

// ===== ذخیره/بارگذاری =====
void loadSettings() {
  preferences.begin("irrigation", true);
  for (int i = 0; i < 4; i++) {
    dryValues[i] = preferences.getInt(("dry" + String(i)).c_str(), 3000);
    wetValues[i] = preferences.getInt(("wet" + String(i)).c_str(), 1200);
    lastWateringDuration[i] = preferences.getULong(("lastDur" + String(i)).c_str(), 0);
    maxWateringMinutes[i] = preferences.getInt(("maxMin" + String(i)).c_str(), 60);
  }
  dryThreshold = preferences.getInt("dryTh", 30);
  wetThreshold = preferences.getInt("wetTh", 90);
  autoMode = preferences.getBool("autoMode", true);

  bool wasWatering = preferences.getBool("wateringActive", false);
  int savedZone = preferences.getInt("seqZone", -1);
  mainValveStatus = preferences.getBool("mainValve", false);
  mainValveWasOpenBefore = preferences.getBool("valveWasOpen", false);
  irrigationDone = preferences.getBool("irrigDone", false);
  cycleComplete = preferences.getBool("cycleComp", false);
  waitingForApproval = preferences.getBool("waiting", false);

  unsigned long savedElapsed[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; i++) {
    relayState[i] = preferences.getBool(("relState" + String(i)).c_str(), false);
    alarmActive[i] = preferences.getBool(("alarm" + String(i)).c_str(), false);
    savedElapsed[i] = preferences.getULong(("elapsed" + String(i)).c_str(), 0);
    relayStartTime[i] = 0;
  }
  preferences.end();

  if (wasWatering && savedZone >= 0 && savedZone < 4) {
    autoSequenceZone = savedZone;
    autoWateringActive = true;

    for (int i = 0; i < 4; i++) {
      if (relayState[i]) {
        digitalWrite(relayPins[i], LOW);
        relayStartTime[i] = (savedElapsed[i] <= millis()) ? (millis() - savedElapsed[i]) : millis();
      }
    }

    if (mainValveStatus) {
      digitalWrite(mainValvePin, HIGH);
    }

    Serial.println("Irrigation state restored! Zone " + String(savedZone + 1) + " was active.");
  }
}

void saveSettings() {
  preferences.begin("irrigation", false);
  for (int i = 0; i < 4; i++) {
    preferences.putInt(("dry" + String(i)).c_str(), dryValues[i]);
    preferences.putInt(("wet" + String(i)).c_str(), wetValues[i]);
    preferences.putInt(("maxMin" + String(i)).c_str(), maxWateringMinutes[i]);
  }
  preferences.putInt("dryTh", dryThreshold);
  preferences.putInt("wetTh", wetThreshold);
  preferences.putBool("autoMode", autoMode);
  preferences.end();
}

// ===== بررسی دمای ESP32 =====
void checkTemperature() {
  float temp = temperatureRead();

  if (temp > TEMP_WARNING && !thermalWarning) {
    thermalWarning = true;
    thermalWarningTime = millis();
    Serial.println("THERMAL WARNING: " + String(temp) + "C");
    Blynk.logEvent("thermal_warning", "دمای ESP32 بالا رفت: " + String(temp, 1) + "C");
    prefsPutString("lastThermal", "Warning at " + String(temp, 1) + "C");
  }

  if (temp > TEMP_CRITICAL && !thermalCritical) {
    thermalCritical = true;
    Serial.println("THERMAL CRITICAL: " + String(temp) + "C - Turning off WiFi!");
    Blynk.logEvent("thermal_critical", "دمای ESP32 بحرانی: " + String(temp, 1) + "C");
    Blynk.run();
    delay(2000);
    prefsPutString("lastThermal", "Critical at " + String(temp, 1) + "C - WiFi OFF");
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    Blynk.disconnect();
  }

  if (temp > TEMP_SHUTDOWN) {
    Serial.println("THERMAL SHUTDOWN: " + String(temp) + "C - Going to deep sleep!");
    prefsPutString("lastShutdown", "Thermal shutdown at " + String(temp, 1) + "C");
    for (int i = 0; i < 4; i++) setRelay(i, false);
    if (mainValveStatus && !mainValveWasOpenBefore) closeMainValve();
    esp_sleep_enable_timer_wakeup(300 * 1000000ULL);
    esp_deep_sleep_start();
  }

  if (temp < TEMP_WARNING - 5 && thermalWarning) {
    thermalWarning = false;
    thermalCritical = false;
    Blynk.logEvent("thermal_normal", "دمای ESP32 به حالت عادی برگشت: " + String(temp, 1) + "C");
  }
}

// ===== ارسال هوشمند به Blynk =====
void sendToBlynk() {
  if (!dataSending) return;

  Blynk.virtualWrite(V22, temperatureRead());

  static int lastMoisture[4] = {-1, -1, -1, -1};
  static bool lastRelay[4] = {false, false, false, false};
  static bool lastAutoMode = true;
  static bool lastAlarm = false;
  static bool lastMainValve = false;
  static bool lastAnyNeed = false;
  static bool lastWaiting = false;

  bool shouldSend = false;
  int currentMoisture[4];

  for (int i = 0; i < 4; i++) {
    currentMoisture[i] = adcToPercent(readAverageADC(sensorPins[i]), i);
    if (lastMoisture[i] == -1 || abs(currentMoisture[i] - lastMoisture[i]) >= 5) shouldSend = true;
    if (relayState[i] != lastRelay[i]) shouldSend = true;
  }

  if (autoMode != lastAutoMode) shouldSend = true;
  if (isAlarmActive() != lastAlarm) shouldSend = true;
  if (mainValveStatus != lastMainValve) shouldSend = true;

  bool anyNeed = anyZoneNeedsWater();
  if (anyNeed != lastAnyNeed) shouldSend = true;
  if (waitingForApproval != lastWaiting) shouldSend = true;

  if (shouldSend) {
    for (int i = 0; i < 4; i++) {
      Blynk.virtualWrite(V1 + i, currentMoisture[i]);
      Blynk.virtualWrite(V5 + i, relayState[i] ? 1 : 0);
      lastMoisture[i] = currentMoisture[i];
      lastRelay[i] = relayState[i];
    }

    Blynk.virtualWrite(V9, anyNeed ? 1 : 0);
    Blynk.virtualWrite(V11, autoMode ? 1 : 0);
    Blynk.virtualWrite(V12, irrigationDone ? 1 : 0);
    Blynk.virtualWrite(V13, mainValveStatus ? 1 : 0);
    Blynk.virtualWrite(V14, autoWateringActive ? 0 : 1);

    for (int i = 0; i < 4; i++) {
      if (relayState[i] && relayStartTime[i] > 0) {
        unsigned long elapsed = (millis() - relayStartTime[i]) / 1000;
        Blynk.virtualWrite(V16 + i, elapsed);
      } else {
        Blynk.virtualWrite(V16 + i, lastWateringDuration[i]);
      }
    }

    lastAutoMode = autoMode;
    lastAlarm = isAlarmActive();
    lastMainValve = mainValveStatus;
    lastAnyNeed = anyNeed;
    lastWaiting = waitingForApproval;
  }
}

// ===== صفحه اصلی =====
String getMainPage() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<meta http-equiv='refresh' content='10'>";
  html += "<title>کنترلر آبیاری</title>";
  html += "<style>";
  html += "body{font-family:Tahoma,Arial;margin:15px;background:#f0f0f0;direction:rtl;}";
  html += "h1{color:#333;text-align:center;font-size:22px;}";
  html += ".info{background:#e3f2fd;padding:8px;border-radius:8px;margin:10px 0;font-size:13px;text-align:center;}";
  html += ".mode-card{background:white;padding:12px;margin:10px 0;border-radius:8px;box-shadow:0 2px 4px rgba(0,0,0,0.1);text-align:center;}";
  html += ".grid{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:10px;}";
  html += "@media(max-width:400px){.grid{grid-template-columns:1fr;}}";
  html += ".zone-card{background:white;padding:12px;border-radius:8px;box-shadow:0 2px 4px rgba(0,0,0,0.1);}";
  html += ".zone-card.alarm{background:#ffebee;border:2px solid #f44336;}";
  html += ".zone-card.active{background:#e8f5e9;border:2px solid #4CAF50;}";
  html += ".zone-title{font-size:16px;font-weight:bold;color:#333;margin-bottom:8px;text-align:center;}";
  html += ".row{display:flex;align-items:center;justify-content:space-between;margin:6px 0;font-size:14px;}";
  html += ".btn{padding:8px 12px;margin:3px;border:none;border-radius:5px;cursor:pointer;font-size:13px;font-family:Tahoma;width:100%;}";
  html += ".btn-on{background:#4CAF50;color:white;}";
  html += ".btn-off{background:#f44336;color:white;}";
  html += ".btn-mode{background:#2196F3;color:white;padding:10px 20px;font-size:15px;}";
  html += ".btn-cal{background:#9C27B0;color:white;padding:10px 20px;font-size:15px;}";
  html += ".btn-approve{background:#FF9800;color:white;padding:10px 20px;font-size:14px;}";
  html += ".btn-next{background:#607D8B;color:white;padding:10px 20px;font-size:14px;}";
  html += ".led{display:inline-block;width:16px;height:16px;border-radius:50%;}";
  html += ".led-green{background:#4CAF50;}.led-red{background:#f44336;}.led-gray{background:#9E9E9E;}.led-yellow{background:#FFC107;}";
  html += ".progress-bg{background:#e0e0e0;border-radius:10px;height:20px;overflow:hidden;margin-top:4px;}";
  html += ".progress-bar{height:100%;border-radius:10px;}";
  html += ".thresholds{position:relative;height:14px;font-size:10px;color:#666;}";
  html += ".thresholds span{position:absolute;transform:translateX(50%);}";
  html += "</style></head><body>";

  html += "<h1>کنترلر آبیاری</h1>";
  html += "<div class='info'>";
  if (WiFi.status() == WL_CONNECTED) html += "متصل | IP: " + WiFi.localIP().toString();
  else html += "آفلاین | AP: " + WiFi.softAPIP().toString();
  html += "</div>";

  float temp = temperatureRead();
  html += "<div class='info'>دمای ESP32: <b>" + String(temp, 1) + "C</b></div>";

  if (thermalWarning) html += "<div class='mode-card'><b>هشدار حرارتی: " + String(temp, 1) + "C</b></div>";
  if (isAlarmActive()) html += "<div class='mode-card'><b>آلارم فعال!</b></div>";
  if (waitingForApproval) html += "<div class='mode-card'><b>منتظر تایید...</b></div>";
  if (!autoMode && countActiveRelays() > 1) html += "<div class='mode-card'><b>چند زون همزمان باز است!</b></div>";

  html += "<div class='mode-card'><a href='/next'><button class='btn btn-next'>NEXT</button></a></div>";
  html += "<div class='mode-card'><div class='row'><span>حالت: <b>" + String(autoMode ? "اتوماتیک" : "دستی") + "</b></span><span class='led " + String(autoMode ? "led-green" : "led-yellow") + "'></span></div><a href='/toggleMode'><button class='btn btn-mode'>تغییر حالت</button></a></div>";
  html += "<div class='mode-card'><div class='row'><span>شیر اصلی: <b>" + String(mainValveStatus ? "باز" : "بسته") + "</b></span><span class='led " + String(mainValveStatus ? "led-green" : "led-gray") + "'></span></div><a href='/mainValve?state=" + String(mainValveStatus ? 0 : 1) + "'><button class='btn " + String(mainValveStatus ? "btn-off" : "btn-on") + "'>" + String(mainValveStatus ? "بستن شیر اصلی" : "باز کردن شیر اصلی") + "</button></a></div>";

  html += "<div class='grid'>";
  for (int i = 0; i < 4; i++) {
    int adcValue = readAverageADC(sensorPins[i]);
    int percent = adcToPercent(adcValue, i);
    String barColor = (percent < dryThreshold) ? "#f44336" : ((percent > wetThreshold) ? "#4CAF50" : "#FFC107");

    html += "<div class='zone-card" + String(alarmActive[i] ? " alarm" : ((relayState[i] && autoMode) ? " active" : "")) + "'>";
    html += "<div class='zone-title'>زون " + String(i + 1) + "</div>";
    html += "<div class='row'><span>رطوبت:</span><b>" + String(percent) + "%</b></div>";
    html += "<div class='progress-bg'><div class='progress-bar' style='background:" + barColor + ";width:" + String(percent) + "%;'></div></div>";
    html += "<div class='thresholds'><span style='right:" + String(dryThreshold) + "%;'>" + String(dryThreshold) + "%</span><span style='right:" + String(wetThreshold) + "%;'>" + String(wetThreshold) + "%</span></div>";
    html += "<div class='row'><span>شیر: <b>" + String(relayState[i] ? "باز" : "بسته") + "</b></span><span class='led " + String(relayState[i] ? "led-green" : "led-gray") + "'></span></div>";

    if (relayState[i] && relayStartTime[i] > 0) {
      unsigned long elapsed = (millis() - relayStartTime[i]) / 1000;
      html += "<div class='row'><span>زمان:</span><b>" + formatTime(elapsed) + "</b></div>";
    } else if (lastWateringDuration[i] > 0) {
      html += "<div class='row'><span>آخرین:</span><span>" + formatTime(lastWateringDuration[i]) + "</span></div>";
    }

    if (alarmActive[i]) {
      html += "<a href='/continue?num=" + String(i) + "'><button class='btn btn-approve'>CONTINUE</button></a>";
      html += "<a href='/next'><button class='btn btn-next'>NEXT</button></a>";
    }
    if (!autoMode && !alarmActive[i]) {
      html += "<a href='/relay?num=" + String(i) + "&state=1'><button class='btn btn-on'>باز کردن</button></a>";
      html += "<a href='/relay?num=" + String(i) + "&state=0'><button class='btn btn-off'>بستن</button></a>";
    }
    html += "</div>";
  }
  html += "</div>";
  html += "<div class='mode-card'><a href='/calibration'><button class='btn btn-cal'>کالیبراسیون</button></a></div>";
  html += "</body></html>";
  return html;
}

// ===== صفحه کالیبراسیون =====
String getCalibrationPage() {
  String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>کالیبراسیون</title></head><body style='font-family:Tahoma;direction:rtl;'>";
  html += "<h2>کالیبراسیون</h2>";
  html += "<form action='/setThresholds' method='GET'>خشک: <input type='number' name='dry' value='" + String(dryThreshold) + "'> مرطوب: <input type='number' name='wet' value='" + String(wetThreshold) + "'> <input type='submit' value='ذخیره'></form><br>";
  html += "<form action='/setMaxTimes' method='GET'>";
  for (int i = 0; i < 4; i++) html += "زون " + String(i + 1) + ": <input type='number' name='z" + String(i) + "' value='" + String(maxWateringMinutes[i]) + "'> ";
  html += "<input type='submit' value='ذخیره زمان'></form><br>";
  for (int i = 0; i < 4; i++) {
    int adcValue = readAverageADC(sensorPins[i]);
    html += "<div><b>سنسور " + String(i + 1) + "</b> (ADC: " + String(adcValue) + ", خشک: " + String(dryValues[i]) + ", مرطوب: " + String(wetValues[i]) + ") ";
    html += "<a href='/setDry?num=" + String(i) + "'>ثبت خشک</a> | <a href='/setWet?num=" + String(i) + "'>ثبت مرطوب</a>";
    html += "<form action='/setDryManual' method='GET' style='display:inline;'><input type='hidden' name='num' value='" + String(i) + "'><input type='number' name='value' value='" + String(dryValues[i]) + "'><input type='submit' value='خشک دستی'></form>";
    html += "<form action='/setWetManual' method='GET' style='display:inline;'><input type='hidden' name='num' value='" + String(i) + "'><input type='number' name='value' value='" + String(wetValues[i]) + "'><input type='submit' value='مرطوب دستی'></form></div><hr>";
  }
  html += "<a href='/'>بازگشت</a></body></html>";
  return html;
}

// ===== هندلرها =====
void handleRoot() { server.send(200, "text/html; charset=utf-8", getMainPage()); }
void handleCalibration() { server.send(200, "text/html; charset=utf-8", getCalibrationPage()); }

void handleToggleMode() {
  autoMode = !autoMode;
  for (int i = 0; i < 4; i++) if (relayState[i]) setRelay(i, false);
  autoWateringActive = false;
  autoSequenceZone = -1;
  cycleComplete = false;
  waitingForApproval = false;
  saveSettings();
  Blynk.virtualWrite(V11, autoMode ? 1 : 0);
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleMainValve() {
  int state = server.arg("state").toInt();
  if (state == 1) openMainValve();
  else closeMainValve();
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleRelay() {
  int num = server.arg("num").toInt();
  int state = server.arg("state").toInt();
  if (num >= 0 && num < 4 && !autoMode && !alarmActive[num]) setRelay(num, state == 1);
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleContinue() {
  int num = server.arg("num").toInt();
  if (num >= 0 && num < 4 && alarmActive[num]) {
    alarmActive[num] = false;
    relayStartTime[num] = millis();
    setRelay(num, true);
    autoWateringActive = true;
    autoSequenceZone = num;
  }
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleNext() {
  for (int i = 0; i < 4; i++) {
    if (alarmActive[i]) {
      alarmActive[i] = false;
      break;
    }
  }
  if (autoSequenceZone >= 0 && autoSequenceZone < 4) {
    setRelay(autoSequenceZone, false);
  }
  autoWateringActive = false;
  startNextZone();
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleSetDry() {
  int num = server.arg("num").toInt();
  if (num >= 0 && num < 4) { dryValues[num] = readAverageADC(sensorPins[num]); saveSettings(); }
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

void handleSetWet() {
  int num = server.arg("num").toInt();
  if (num >= 0 && num < 4) { wetValues[num] = readAverageADC(sensorPins[num]); saveSettings(); }
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

void handleSetDryManual() {
  int num = server.arg("num").toInt();
  int value = server.arg("value").toInt();
  if (num >= 0 && num < 4 && value >= 0 && value <= 4095) { dryValues[num] = value; saveSettings(); }
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

void handleSetWetManual() {
  int num = server.arg("num").toInt();
  int value = server.arg("value").toInt();
  if (num >= 0 && num < 4 && value >= 0 && value <= 4095) { wetValues[num] = value; saveSettings(); }
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

void handleSetThresholds() {
  if (server.hasArg("dry")) { int d = server.arg("dry").toInt(); if (d >= 0 && d <= 100) dryThreshold = d; }
  if (server.hasArg("wet")) { int w = server.arg("wet").toInt(); if (w >= 0 && w <= 100) wetThreshold = w; }
  saveSettings();
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

void handleSetMaxTimes() {
  for (int i = 0; i < 4; i++) {
    String argName = "z" + String(i);
    if (server.hasArg(argName)) {
      int val = server.arg(argName).toInt();
      if (val >= 1 && val <= 300) maxWateringMinutes[i] = val;
    }
  }
  saveSettings();
  server.sendHeader("Location", "/calibration");
  server.send(302);
}

// ===== Blynk Virtual Pins =====
BLYNK_WRITE(V10) {
  bool enable = param.asInt();
  if (enable) {
    waitingForApproval = false;
    Blynk.virtualWrite(V9, 0);
    autoSequenceZone = -1;
    cycleComplete = false;
    startNextZone();
  } else {
    waitingForApproval = false;
    Blynk.virtualWrite(V9, 0);
    finishWatering();
  }
}

BLYNK_WRITE(V11) {
  autoMode = param.asInt();
  for (int i = 0; i < 4; i++) if (relayState[i]) setRelay(i, false);
  autoWateringActive = false;
  autoSequenceZone = -1;
  cycleComplete = false;
  waitingForApproval = false;
  saveSettings();
}

BLYNK_WRITE(V13) {
  if (param.asInt()) openMainValve();
  else closeMainValve();
}

BLYNK_WRITE(V15) {
  if (param.asInt() == 1 && autoMode) {
    for (int i = 0; i < 4; i++) {
      if (alarmActive[i]) { alarmActive[i] = false; break; }
    }
    if (autoSequenceZone >= 0 && autoSequenceZone < 4) {
      setRelay(autoSequenceZone, false);
    }
    autoWateringActive = false;
    startNextZone();
  }
}

BLYNK_WRITE(V20) {
  dataSending = param.asInt();
}

BLYNK_WRITE(V23) {
  if (param.asInt() == 1) {
    for (int i = 0; i < 4; i++) {
      if (alarmActive[i]) {
        alarmActive[i] = false;
        relayStartTime[i] = millis();
        setRelay(i, true);
        autoWateringActive = true;
        autoSequenceZone = i;
        break;
      }
    }
  }
}

// ===== setup =====
void setup() {
  Serial.begin(115200);
  delay(1000);

  esp_task_wdt_init(60, true);
  esp_task_wdt_add(NULL);

  for (int i = 0; i < 4; i++) {
    pinMode(relayPins[i], OUTPUT);
    digitalWrite(relayPins[i], HIGH);
    pinMode(sensorPins[i], INPUT);
  }

  pinMode(mainValvePin, OUTPUT);
  digitalWrite(mainValvePin, LOW);

  loadSettings();

  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(STA_SSID_VAL, STA_PASSWORD_VAL);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    esp_task_wdt_reset();
    delay(1000);
    attempts++;
  }

  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.softAP(AP_SSID_VAL, AP_PASSWORD_VAL);

  Blynk.config(BLYNK_AUTH_TOKEN);
  Blynk.connect(5000);

  String lastShutdown = prefsGetString("lastShutdown", "");
  if (lastShutdown != "") {
    Blynk.logEvent("last_shutdown", "علت خاموشی قبلی: " + lastShutdown);
    prefsPutString("lastShutdown", "");
  }

  server.on("/", handleRoot);
  server.on("/calibration", handleCalibration);
  server.on("/toggleMode", handleToggleMode);
  server.on("/mainValve", handleMainValve);
  server.on("/relay", handleRelay);
  server.on("/continue", handleContinue);
  server.on("/next", handleNext);
  server.on("/setDry", handleSetDry);
  server.on("/setWet", handleSetWet);
  server.on("/setDryManual", handleSetDryManual);
  server.on("/setWetManual", handleSetWetManual);
  server.on("/setThresholds", handleSetThresholds);
  server.on("/setMaxTimes", handleSetMaxTimes);
  server.begin();

  blynkTimer.setInterval(300000L, sendToBlynk);
}

// ===== loop =====
void loop() {
  esp_task_wdt_reset();
  server.handleClient();
  Blynk.run();
  blynkTimer.run();

  static unsigned long lastTempCheck = 0;
  if (millis() - lastTempCheck >= 5000) {
    lastTempCheck = millis();
    checkTemperature();
  }

  for (int i = 0; i < 4; i++) {
    if (relayState[i] && relayStartTime[i] > 0) {
      unsigned long elapsed = millis() - relayStartTime[i];
      unsigned long maxTime = maxWateringMinutes[i] * 60000UL;
      if (elapsed >= maxTime && !alarmActive[i]) {
        alarmActive[i] = true;
        setRelay(i, false);
      }
    }
  }

  if (autoMode) {
    static unsigned long lastCheck = 0;
    if (millis() - lastCheck >= 5000) {
      lastCheck = millis();
      if (!autoWateringActive && !cycleComplete && !waitingForApproval && !isAlarmActive()) {
        autoSequenceZone = -1;
        startNextZone();
      }
      if (autoWateringActive && autoSequenceZone >= 0 && autoSequenceZone < 4) {
        int adcValue = readAverageADC(sensorPins[autoSequenceZone]);
        int percent = adcToPercent(adcValue, autoSequenceZone);
        if (percent > wetThreshold) {
          setRelay(autoSequenceZone, false);
          autoWateringActive = false;
          startNextZone();
        }
      }
    }
  }

  static unsigned long lastRecovery = 0;
  if (millis() - lastRecovery >= 30000) {
    lastRecovery = millis();
    if (WiFi.status() != WL_CONNECTED && WiFi.getMode() != WIFI_OFF) {
      WiFi.disconnect();
      delay(100);
      WiFi.begin(STA_SSID_VAL, STA_PASSWORD_VAL);
    } else if (WiFi.status() == WL_CONNECTED && !Blynk.connected()) {
      Blynk.disconnect();
      delay(100);
      Blynk.connect(5000);
    }
  }

  static unsigned long lastSave = 0;
  if (millis() - lastSave >= 30000) {
    lastSave = millis();
    preferences.begin("irrigation", false);
    preferences.putBool("wateringActive", autoWateringActive);
    preferences.putInt("seqZone", autoSequenceZone);
    preferences.putBool("mainValve", mainValveStatus);
    preferences.putBool("valveWasOpen", mainValveWasOpenBefore);
    preferences.putBool("irrigDone", irrigationDone);
    preferences.putBool("cycleComp", cycleComplete);
    preferences.putBool("waiting", waitingForApproval);
    for (int i = 0; i < 4; i++) {
      preferences.putBool(("relState" + String(i)).c_str(), relayState[i]);
      preferences.putBool(("alarm" + String(i)).c_str(), alarmActive[i]);
      if (relayState[i] && relayStartTime[i] > 0) {
        preferences.putULong(("elapsed" + String(i)).c_str(), millis() - relayStartTime[i]);
      }
    }
    preferences.end();
  }

  delay(10);
}
