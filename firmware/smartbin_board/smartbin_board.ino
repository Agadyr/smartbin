#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <Preferences.h>
#include <time.h>
#include <HTTPClient.h>
#include <ArduinoOTA.h>
#include <HTTPUpdate.h>

// Wi-Fi, токен бота, ключ платы и пароль OTA лежат в secrets.h (файл в .gitignore).
// Скопируйте secrets.example.h в secrets.h и впишите свои значения.
#include "secrets.h"

// ========== OTA (update over Wi-Fi) ==========
const char* OTA_HOST = "SmartBin-SB0001";
const char* FW_VERSION = "smartbin-1.5.1";

// ========== SMARTBIN CLOUD ==========
const char* CLOUD_URL = "https://smartbin-azure.vercel.app/api/live";
const unsigned long CLOUD_INTERVAL = 3000;
int cloudVer = 0;                 // settings version from the site
String cloudAcks = "";            // command confirmations for next packet
volatile bool beepReq = false;
volatile unsigned long lastFireMs = 0;   // fire stays visible on the site 5 s    // "beep" from the site
SemaphoreHandle_t prefsLock = NULL;

// ========== WIFI / TELEGRAM ==========


WiFiClientSecure telegramClient;
UniversalTelegramBot bot(BOT_TOKEN, telegramClient);

const unsigned long FIRE_INTERVAL = 60000;
const unsigned long FULL_INTERVAL = 300000;
const unsigned long TELEGRAM_INTERVAL = 2000;

unsigned long lastFireMessage = 0;
unsigned long lastFullMessage = 0;
unsigned long lastTelegramCheck = 0;
unsigned long lastWiFiReconnect = 0;

bool fireMessageSent = false;
bool fullMessageSent = false;
bool warnMessageSent = false;

// ========== SETTINGS SAVED IN FLASH ==========
Preferences prefs;
int fullPercentSet = 95;      // /setfull
int warnPercent = 80;         // /setwarn
int openSeconds = 3;          // /setopen
bool soundOn = true;          // /sound on|off

// ========== EXTRA RECIPIENTS ==========
const int MAX_SUBS = 5;
String subs[MAX_SUBS];
int subCount = 0;
String lastAccessRequest = "";

// ========== REMOTE DOOR ==========
volatile bool remoteOpenReq = false;
volatile bool remoteCloseReq = false;
bool remoteOpen = false;
const unsigned long REMOTE_OPEN_MS = 60000;

// ========== STATISTICS ==========
int opensToday = 0;
long opensTotal = 0;
int fullToday = 0;
int statDay = -1;
String lastFullTime = "-";
bool prevBinFull = false;

// ========== NEW MODES ==========
bool cleaningMode = false;            // "Вынос мусора": door stays open
const unsigned long CLEANING_MS = 600000;   // 10 min max
bool testMode = false;                // servo self-test
volatile bool cleaningReq = false;
volatile bool cleaningStopReq = false;
volatile bool testReq = false;
volatile bool rebootReq = false;
bool lockOn = false;                  // night lock
String lockFrom = "23:00";
String lockTo = "07:00";
bool nightLocked = false;             // recalculated every second
unsigned long lastLockCheck = 0;
unsigned long statEmpties = 0;        // finished "Вынос мусора"
volatile bool cloudRebootReq = false;
String otaUrl = "";
int otaId = 0;
unsigned long statFires = 0, statFulls = 0, statBlocked = 0;
bool prevFireStat = false;

// ================= OLED =================
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Servo motor;

// ================= PINS =================
const int trigPin = 5;
const int echoPin = 18;
const int irPin = 26;
const int servoPin = 13;
const int buzzerPin = 25;
const int flameDO = 27;
const int flameAO = 34;

// ================= SETTINGS =================
const float EMPTY_CM = 10.0;
const float FULL_CM = 2.0;
const int FULL_PERCENT = 95;

const int IR_ACTIVE = LOW;
const int FIRE_ACTIVE = HIGH;

const int BUZZER_ON = LOW;
const int BUZZER_OFF = HIGH;

// ================= DATA =================
float distanceCM = -1;
int fillPercent = 0;
int flameAnalog = 0;

bool distanceValid = false;
bool binFull = false;
bool irDetected = false;
bool fireDetected = false;

bool doorOpen = false;
bool readyToOpen = true;
bool showFullWarning = false;
bool blinkVisible = true;

unsigned long openTime = 0;
unsigned long lastSensor = 0;
unsigned long lastOLED = 0;
unsigned long lastSerial = 0;
unsigned long lastBlink = 0;

// ================= BUZZER =================
// 0 = OFF
// 1 = TWO SHORT BEEPS
// 2 = LONG BEEP
// 3 = SOS
int beepMode = 0;
int beepStep = 0;
unsigned long beepTime = 0;

// SOS: ... --- ...
// БҰЛ МӘНДЕР ӨЗГЕРТІЛМЕДІ
const unsigned int sosTimes[] = {
  150,150,150,150,150,450,
  450,150,450,150,450,450,
  150,150,150,150,150,900
};

const int SOS_STEPS = 18;

void buzzer(bool on) {
  digitalWrite(
    buzzerPin,
    on ? BUZZER_ON : BUZZER_OFF
  );
}

void stopBeep() {
  beepMode = 0;
  beepStep = 0;
  buzzer(false);
}

void startBeep(int mode) {
  if (!soundOn && mode != 3) return;  // fire SOS always sounds
  beepMode = mode;
  beepStep = 0;
  beepTime = millis();
  buzzer(true);
}

void updateBuzzer() {
  if (beepMode == 0) return;

  unsigned long now = millis();

  if (beepMode == 1) {
    // Two short beeps
    if (now - beepTime >= 150) {
      beepTime = now;
      beepStep++;

      if (beepStep == 1) buzzer(false);
      else if (beepStep == 2) buzzer(true);
      else stopBeep();
    }
  }
  else if (beepMode == 2) {
    // Long beep: 2 seconds
    if (now - beepTime >= 2000) {
      stopBeep();
    }
  }
  else if (beepMode == 3) {
    // Repeating Morse SOS
    if (now - beepTime >= sosTimes[beepStep]) {
      beepTime = now;
      beepStep++;

      if (beepStep >= SOS_STEPS) {
        beepStep = 0;
      }

      buzzer(beepStep % 2 == 0);
    }
  }
}

// ================= ULTRASONIC =================
float readDistance() {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);

  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  unsigned long duration =
    pulseIn(echoPin, HIGH, 12000);

  if (duration == 0) return -1;

  float cm = duration * 0.0343 / 2.0;

  if (cm < 1.5 || cm > 100) return -1;

  return cm;
}

// ---------- distance filter ----------
// One reading every 100 ms goes into a buffer of the last 9.
// The fill level changes only when the readings are steady
// (spread <= 1 cm) and the new value has held for 3 seconds.
// While the lid is open, and 3 s after it closes, the level is frozen
// (hand, lid and trash falling in give false echoes).
// Single missed echoes are ignored; ERROR only after 2 s of no echo.
const int DBUF = 5;
float dbuf[DBUF];
int dcount = 0, didx = 0, missCount = 0;
bool haveLevel = false;
float candidateCM = -1;
float rawMedian = -1;
unsigned long candidateSince = 0;
unsigned long freezeUntil = 0;
const float STEADY_CM = 2.0;
const float SAME_CM = 0.6;
const unsigned long CONFIRM_MS = 500;

void applyLevel(float cm) {
  distanceCM = cm;
  float percent = (EMPTY_CM - cm) * 100.0 / (EMPTY_CM - FULL_CM);
  fillPercent = constrain((int)round(percent), 0, 100);
  binFull = (fillPercent >= fullPercentSet);
  distanceValid = true;
  haveLevel = true;
}

void updateDistance() {
  float cm = readDistance();
  if (cm > 0) {
    dbuf[didx] = cm;
    didx = (didx + 1) % DBUF;
    if (dcount < DBUF) dcount++;
    missCount = 0;
  } else if (++missCount >= 20) {
    distanceValid = false;
    distanceCM = -1;
    haveLevel = false;
    dcount = 0;
    candidateSince = 0;
    return;
  }

  if (dcount < 3) return;

  float v[DBUF];
  for (int i = 0; i < dcount; i++) v[i] = dbuf[i];
  for (int i = 1; i < dcount; i++) {          // insertion sort
    float x = v[i]; int j = i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
  float med = v[dcount / 2];
  rawMedian = med;
  bool steady = (v[dcount - 2] - v[1]) <= STEADY_CM;   // ignore one outlier each side

  if (!haveLevel) {
    if (steady) applyLevel(med);
    return;
  }

  binFull = (fillPercent >= fullPercentSet);   // settings may change

  if (doorOpen || millis() < freezeUntil) {
    candidateSince = 0;
    return;
  }

  if (fabs(med - distanceCM) < SAME_CM || !steady) {
    candidateSince = 0;
    return;
  }

  if (candidateSince == 0 || fabs(med - candidateCM) >= SAME_CM) {
    candidateCM = med;
    candidateSince = millis();
  } else if (millis() - candidateSince >= CONFIRM_MS) {
    applyLevel(med);
    candidateSince = 0;
  }
}

void readSensors() {
  updateDistance();

  irDetected =
    (digitalRead(irPin) == IR_ACTIVE);

  fireDetected =
    (digitalRead(flameDO) == FIRE_ACTIVE);

  flameAnalog = analogRead(flameAO);
}

// ================= SERVO =================
void openDoor() {
  if (binFull || !distanceValid || fireDetected) {
    return;
  }

  motor.write(90);
  doorOpen = true;
  remoteOpen = false;
  openTime = millis();
  opensToday++;
  opensTotal++;

  startBeep(1);

  Serial.println(">>> ESIK ASHYLDY: 90 GRADUS");
  Serial.println(">>> BUZZER: 2 QYSQA DYBYS");
}

String timeNow();

void openDoorRemote() {
  if (fireDetected) return;

  motor.write(90);
  doorOpen = true;
  remoteOpen = true;
  openTime = millis();
  opensToday++;
  opensTotal++;
  startBeep(1);

  Serial.println(">>> ESIK TELEGRAM ARQYLY ASHYLDY");
}

int hhmm(const String& v) {
  return v.substring(0, 2).toInt() * 60 + v.substring(3, 5).toInt();
}

String clockNow() {
  struct tm t;
  if (!getLocalTime(&t, 5)) return "";
  char b[6];
  snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  return String(b);
}

bool isNightLocked() {
  if (!lockOn) return false;
  struct tm t;
  if (!getLocalTime(&t, 5)) return false;   // no time yet: don't lock
  int now = t.tm_hour * 60 + t.tm_min, a = hhmm(lockFrom), b = hhmm(lockTo);
  if (a == b) return false;
  return a < b ? (now >= a && now < b) : (now >= a || now < b);
}

void closeDoor() {
  freezeUntil = millis() + 300;
  motor.write(0);
  doorOpen = false;
  remoteOpen = false;
  cleaningMode = false;
  testMode = false;

  Serial.println(">>> ESIK JABYLDY: 0 GRADUS");
}

// ================= OLED =================
void updateOLED() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  if (fireDetected) {
    if (blinkVisible) {
      display.setTextSize(2);
      display.setCursor(25, 10);
      display.println("ORT!");

      display.setTextSize(2);
      display.setCursor(10, 37);
      display.println("SHYQTY!");
    }
  }
  else {
    display.setTextSize(1);
    display.setCursor(15, 0);
    display.println("AQYLDY QOQYS");

    display.drawLine(0, 13, 127, 13, WHITE);

    if (!distanceValid) {
      display.setTextSize(2);
      display.setCursor(20, 22);
      display.println("ERROR");

      display.setTextSize(1);
      display.setCursor(10, 53);
      display.println("SENSOR TEKSER");
    }
    else if (binFull && showFullWarning) {
      display.setTextSize(2);
      display.setCursor(29, 17);
      display.println("TOLDY!");

      display.setTextSize(1);
      display.setCursor(8, 46);
      display.println("ESIK ASHYLMAIDY");
    }
    else {
      display.setTextSize(3);
      display.setCursor(
        fillPercent == 100 ? 15 : 25, 20
      );

      display.print(fillPercent);
      display.println("%");

      display.setTextSize(1);
      display.setCursor(0, 55);

      if (binFull) {
        display.println("TOLDY! ESIK JABYQ");
      }
      else if (doorOpen) {
        display.println("ESIK ASHYQ");
      }
      else {
        display.println("ESIK JABYQ");
      }
    }
  }

  display.display();
}

// ================= SERIAL MONITOR =================
void printStatus() {
  Serial.println();
  Serial.println("====== SMART BIN ======");

  Serial.print("DISTANCE: ");
  if (distanceValid) {
    Serial.print(distanceCM, 1);
    Serial.println(" cm");
  } else {
    Serial.println("ERROR");
  }

  Serial.print("RAW: ");
  Serial.println(rawMedian, 1);

  Serial.print("TRASH: ");
  if (distanceValid) {
    Serial.print(fillPercent);
    Serial.println("%");
  } else {
    Serial.println("UNKNOWN");
  }

  Serial.print("IR: ");
  Serial.println(
    irDetected ? "KEDERGI BAR" : "KEDERGI JOQ"
  );

  Serial.print("BIN: ");
  Serial.println(
    !distanceValid ? "SENSOR ERROR" :
    binFull ? "TOLDY" : "BOS"
  );

  Serial.print("FIRE DIGITAL: ");
  Serial.println(digitalRead(flameDO));

  Serial.print("FIRE ANALOG: ");
  Serial.println(flameAnalog);

  Serial.print("FIRE STATUS: ");
  Serial.println(
    fireDetected ? "ORT BAR!" : "ORT JOQ"
  );

  Serial.print("SERVO: ");
  Serial.println(
    doorOpen ? "90 DEG" : "0 DEG"
  );

  Serial.print("BUZZER: ");
  if (beepMode == 0) Serial.println("OFF");
  else if (beepMode == 1) Serial.println("2 SHORT");
  else if (beepMode == 2) Serial.println("LONG");
  else Serial.println("SOS");

  Serial.println("=======================");
}

// ================= SETTINGS STORAGE =================
void saveSettings() {
  if (prefsLock) xSemaphoreTake(prefsLock, portMAX_DELAY);
  prefs.begin("smartbin", false);
  prefs.putInt("ver", cloudVer);
  prefs.putBool("lockOn", lockOn);
  prefs.putString("lockFrom", lockFrom);
  prefs.putString("lockTo", lockTo);
  prefs.putULong("empties", statEmpties);
  prefs.putInt("full", fullPercentSet);
  prefs.putInt("warn", warnPercent);
  prefs.putInt("open", openSeconds);
  prefs.putBool("sound", soundOn);

  String list = "";
  for (int i = 0; i < subCount; i++) {
    if (i > 0) list += ",";
    list += subs[i];
  }
  prefs.putString("subs", list);
  prefs.end();
  if (prefsLock) xSemaphoreGive(prefsLock);
}

void loadSettings() {
  prefs.begin("smartbin", true);
  fullPercentSet = prefs.getInt("full", 95);
  warnPercent = prefs.getInt("warn", 80);
  openSeconds = prefs.getInt("open", 3);
  soundOn = prefs.getBool("sound", true);
  cloudVer = prefs.getInt("ver", 0);
  lockOn = prefs.getBool("lockOn", false);
  lockFrom = prefs.getString("lockFrom", "23:00");
  lockTo = prefs.getString("lockTo", "07:00");
  statEmpties = prefs.getULong("empties", 0);
  String list = prefs.getString("subs", "");
  prefs.end();

  subCount = 0;
  while (list.length() > 0 && subCount < MAX_SUBS) {
    int comma = list.indexOf(',');
    String id = comma < 0 ? list : list.substring(0, comma);
    id.trim();
    if (id.length() > 0) subs[subCount++] = id;
    if (comma < 0) break;
    list = list.substring(comma + 1);
  }
}

// ================= TIME =================
String timeNow() {
  struct tm t;
  if (getLocalTime(&t, 10)) {
    char buf[20];
    strftime(buf, sizeof(buf), "%d.%m %H:%M", &t);
    return String(buf);
  }
  unsigned long m = millis() / 60000;
  return "іске қосылғаннан " + String(m) + " мин кейін";
}

void updateStatDay() {
  struct tm t;
  if (!getLocalTime(&t, 10)) return;
  if (statDay != t.tm_yday) {
    if (statDay != -1) {
      opensToday = 0;
      fullToday = 0;
    }
    statDay = t.tm_yday;
  }
}

// ================= USERS =================
bool isOwner(const String& id) {
  return id == String(CHAT_ID);
}

bool isAllowed(const String& id) {
  if (isOwner(id)) return true;
  for (int i = 0; i < subCount; i++) {
    if (subs[i] == id) return true;
  }
  return false;
}

bool addSub(const String& id) {
  if (isAllowed(id) || subCount >= MAX_SUBS) return false;
  subs[subCount++] = id;
  saveSettings();
  return true;
}

bool removeSub(const String& id) {
  for (int i = 0; i < subCount; i++) {
    if (subs[i] == id) {
      for (int j = i; j < subCount - 1; j++) subs[j] = subs[j + 1];
      subCount--;
      saveSettings();
      return true;
    }
  }
  return false;
}

// ================= KEYBOARDS =================
const char* MAIN_KEYBOARD =
  "[[\"📊 Статус\",\"📈 Статистика\"],"
  "[\"🔓 Ашу\",\"🔒 Жабу\"],"
  "[\"🧹 Тазалау\",\"🧪 Тест\"],"
  "[\"⚙️ Баптаулар\"]]";

void sendMenu(const String& chatId, const String& text) {
  bot.sendMessageWithReplyKeyboard(chatId, text, "", MAIN_KEYBOARD, true);
}

// ================= TELEGRAM TEXTS =================
String telegramStatus() {
  String msg = "🗑 АҚЫЛДЫ ҚОҚЫС ЖӘШІГІ\n\n";

  if (distanceValid) {
    msg += "📊 Толуы: " + String(fillPercent) + "%\n";
    msg += "📏 Қашықтық: " + String(distanceCM, 1) + " см\n";
    msg += binFull ? "⚠️ Шелек толды!\n" : "✅ Шелек толмаған\n";
  }
  else {
    msg += "⚠️ Қашықтық датчигінің қатесі\n";
    msg += "📊 Толуы: белгісіз\n";
  }

  msg += fireDetected ? "🔥 ӨРТ БАР!\n" : "✅ Өрт жоқ\n";
  msg += doorOpen ? "🚪 Есік ашық\n" : "🚪 Есік жабық\n";

  return msg;
}

String telegramStats() {
  String msg = "📈 СТАТИСТИКА\n\n";
  msg += "🚪 Бүгін ашылды: " + String(opensToday) + " рет\n";
  msg += "🔢 Барлығы (қосылғаннан бері): " + String(opensTotal) + " рет\n";
  msg += "🗑 Бүгін толды: " + String(fullToday) + " рет\n";
  msg += "🕒 Соңғы рет толды: " + lastFullTime + "\n";
  msg += "📊 Қазір: " +
    (distanceValid ? String(fillPercent) + "%" : String("белгісіз")) + "\n";
  return msg;
}

String telegramSettings() {
  String msg = "⚙️ БАПТАУЛАР\n\n";
  msg += "🗑 Толды деп санау: " + String(fullPercentSet) + "%\n";
  msg += "⚠️ Ескерту: " + String(warnPercent) + "%\n";
  msg += "🚪 Есік ашық тұрады: " + String(openSeconds) + " сек\n";
  msg += "🔊 Дыбыс: " + String(soundOn ? "қосулы" : "өшірулі") + "\n";
  msg += "🌙 Түнгі құлып: " +
    (lockOn ? lockFrom + "–" + lockTo : String("өшірулі")) + "\n";
  msg += "👥 Қосымша алушылар: " + String(subCount) + "\n\n";
  msg += "Өзгерту:\n";
  msg += "/setfull 90 — толу шегі (50–100%)\n";
  msg += "/setwarn 80 — ескерту шегі\n";
  msg += "/setopen 5 — есік ашық тұру уақыты (1–30 сек)\n";
  msg += "/sound on | /sound off — дыбыс\n";
  msg += "/users — алушылар тізімі\n";
  msg += "/add ID — алушы қосу\n";
  msg += "/del ID — алушыны өшіру\n";
  msg += "/night 23:00 07:00 — түнде есік ашылмайды, /night off — өшіру\n";
  msg += "/reboot — платаны қайта қосу";
  return msg;
}

void sendSettings(const String& chatId) {
  String kb = "[[{\"text\":\"🔊 Дыбыс: ";
  kb += soundOn ? "ҚОСУЛЫ" : "ӨШІРУЛІ";
  kb += "\",\"callback_data\":\"sound\"}],"
        "[{\"text\":\"👥 Алушылар\",\"callback_data\":\"users\"}]]";
  bot.sendMessageWithInlineKeyboard(chatId, telegramSettings(), "", kb);
}

void sendUsers(const String& chatId) {
  String msg = "👥 АЛУШЫЛАР\n\n👑 Иесі: " + String(CHAT_ID) + "\n";
  if (subCount == 0) {
    msg += "\nҚосымша алушылар жоқ.\n"
           "Жаңа адам ботқа /start жазса, сізге «Қосу» батырмасы келеді.";
    bot.sendMessage(chatId, msg, "");
    return;
  }

  String kb = "[";
  for (int i = 0; i < subCount; i++) {
    msg += String(i + 1) + ". " + subs[i] + "\n";
    if (i > 0) kb += ",";
    kb += "[{\"text\":\"❌ " + subs[i] + " өшіру\",\"callback_data\":\"del:" + subs[i] + "\"}]";
  }
  kb += "]";
  bot.sendMessageWithInlineKeyboard(chatId, msg, "", kb);
}

// ================= TELEGRAM SEND =================
bool sendTelegramMessage(String message) {
  if (WiFi.status() != WL_CONNECTED) return false;

  bool sent = bot.sendMessage(CHAT_ID, message, "");
  for (int i = 0; i < subCount; i++) {
    bot.sendMessage(subs[i], message, "");
  }

  Serial.println(
    sent ? "TELEGRAM SENT" : "TELEGRAM ERROR"
  );

  return sent;
}

// ================= COMMAND HELPERS =================
bool isCmd(const String& c, const char* a, const char* b, const char* d) {
  return c == a || c == b || c == d ||
         c.endsWith(String(" ") + a);
}

int cmdNumber(const String& c) {
  int sp = c.indexOf(' ');
  if (sp < 0) return -1;
  String n = c.substring(sp + 1);
  n.trim();
  if (n.length() == 0) return -1;
  return n.toInt();
}

String cmdArg(const String& c) {
  int sp = c.indexOf(' ');
  if (sp < 0) return "";
  String n = c.substring(sp + 1);
  n.trim();
  return n;
}

void requestOpen(const String& chatId) {
  if (fireDetected) {
    bot.sendMessage(chatId, "🔥 Өрт анықталды! Есік ашылмайды.", "");
    return;
  }
  if (nightLocked) {
    bot.sendMessage(chatId,
      "🌙 Түнгі құлып: " + lockFrom + "–" + lockTo + ". Есік ашылмайды.\n"
      "Қоқысты шығару керек болса «🧹 Тазалау» басыңыз.", "");
    return;
  }
  remoteOpenReq = true;
  bot.sendMessage(chatId,
    "🔓 Есік ашылды.\n"
    "⏱ 60 секундтан кейін өзі жабылады немесе «🔒 Жабу» басыңыз.", "");
}

void requestClose(const String& chatId) {
  remoteCloseReq = true;
  bot.sendMessage(chatId, "🔒 Есік жабылды.", "");
}

String sensorTestText() {
  String m = "🧪 ДАТЧИКТЕР ТЕСТІ\n\n";
  m += distanceValid
    ? "✅ Қашықтық: " + String(distanceCM, 1) + " см (" + String(fillPercent) + "%)\n"
    : String("❌ Қашықтық датчигі жауап бермейді\n");
  m += String("✅ ИК датчик: ") + (irDetected ? "кедергі бар" : "кедергі жоқ") + "\n";
  m += String(fireDetected ? "🔥" : "✅") + " Өрт датчигі: DO=" +
       String(digitalRead(flameDO)) + ", AO=" + String(flameAnalog) + "\n";
  m += "📶 Wi-Fi: " + String(WiFi.RSSI()) + " dBm\n";
  m += "🧠 Бос жад: " + String(ESP.getFreeHeap() / 1024) + " KB\n";
  m += "⏱ Жұмыс уақыты: " + String(millis() / 60000) + " мин\n";
  m += "🕒 Уақыт: " + timeNow() + "\n";
  m += String("🌙 Түнгі құлып қазір: ") + (isNightLocked() ? "қосулы" : "жоқ") + "\n\n";
  m += fireDetected ? "⚠️ Өрт болғандықтан серво тексерілмейді."
                    : "🔄 Серво 1,5 сек ашылып-жабылады, қысқа дыбыс шығады.";
  return m;
}

void requestCleaning(const String& chatId) {
  if (fireDetected) {
    bot.sendMessage(chatId, "🔥 Өрт анықталды! Есік ашылмайды.", "");
    return;
  }
  if (cleaningMode) {
    cleaningStopReq = true;
    bot.sendMessage(chatId, "✅ Тазалау режимі өшірілді, есік жабылды.", "");
    return;
  }
  cleaningReq = true;
  String kb = "[[{\"text\":\"✅ Аяқтадым, жабу\",\"callback_data\":\"cleanstop\"}]]";
  bot.sendMessageWithInlineKeyboard(chatId,
    "🧹 ТАЗАЛАУ РЕЖИМІ\n\n"
    "🔓 Есік ашылды және 10 минут ашық тұрады.\n"
    "Қоқысты шығарып болған соң «Аяқтадым» басыңыз.", "", kb);
}

// ================= CALLBACK BUTTONS =================
void handleCallback(int i) {
  String chatId = bot.messages[i].chat_id;
  String data = bot.messages[i].text;
  bot.answerCallbackQuery(bot.messages[i].query_id);

  if (!isAllowed(chatId)) return;

  if (data == "status") bot.sendMessage(chatId, telegramStatus(), "");
  else if (data == "open") requestOpen(chatId);
  else if (data == "close") requestClose(chatId);
  else if (data == "cleanstop") {
    cleaningStopReq = true;
    bot.sendMessage(chatId, "✅ Тазалау аяқталды, есік жабылды.", "");
  }

  if (!isOwner(chatId)) return;

  if (data == "sound") {
    soundOn = !soundOn;
    if (!soundOn) stopBeep();
    saveSettings();
    sendSettings(chatId);
  }
  else if (data == "users") {
    sendUsers(chatId);
  }
  else if (data.startsWith("add:")) {
    String id = data.substring(4);
    if (addSub(id)) {
      bot.sendMessage(chatId, "✅ Қосылды: " + id, "");
      sendMenu(id, "✅ Сізге рұқсат берілді!\nТөмендегі батырмаларды қолданыңыз.");
    } else {
      bot.sendMessage(chatId, "ℹ️ Қосылмады (бұрын қосылған немесе 5 адамнан көп).", "");
    }
  }
  else if (data.startsWith("del:")) {
    String id = data.substring(4);
    bot.sendMessage(chatId,
      removeSub(id) ? "🗑 Өшірілді: " + id : String("ℹ️ Табылмады: ") + id, "");
  }
}

// ================= TELEGRAM COMMAND =================
void checkTelegram() {
  if (WiFi.status() != WL_CONNECTED) return;

  int newMessages = bot.getUpdates(
    bot.last_message_received + 1
  );

  for (int i = 0; i < newMessages; i++) {
    if (bot.messages[i].type == "callback_query") {
      handleCallback(i);
      continue;
    }

    String chatId = bot.messages[i].chat_id;
    String command = bot.messages[i].text;
    command.trim();

    // Stranger: show their ID and ask the owner once
    if (!isAllowed(chatId)) {
      bot.sendMessage(chatId,
        "⛔ Бұл ботқа рұқсатыңыз жоқ.\n"
        "Сіздің chat ID: " + chatId + "\n"
        "Иесі сізді қосқанша күтіңіз.", "");

      if (lastAccessRequest != chatId) {
        lastAccessRequest = chatId;
        String kb = "[[{\"text\":\"✅ Қосу\",\"callback_data\":\"add:" + chatId + "\"}]]";
        bot.sendMessageWithInlineKeyboard(CHAT_ID,
          "👤 Жаңа адам рұқсат сұрайды:\n" +
          bot.messages[i].from_name + " (ID: " + chatId + ")", "", kb);
      }
      continue;
    }

    String lower = command;
    lower.toLowerCase();

    if (command == "/start" || command == "/help" || lower == "мәзір" || lower == "меню") {
      sendMenu(chatId,
        "🤖 Ақылды қоқыс жәшігі іске қосылды!\n\n"
        "📊 Статус — толуы, өрт, есік\n"
        "📈 Статистика — бүгін неше рет ашылды\n"
        "🔓 Ашу / 🔒 Жабу — есікті қашықтан басқару\n"
        "🧹 Тазалау — қоқысты шығару режимі (есік 10 мин ашық)\n"
        "🧪 Тест — датчиктер мен серво тексеру\n"
        "⚙️ Баптаулар — шектер, дыбыс, түнгі құлып, алушылар");
    }
    else if (command.indexOf("Статус") >= 0 || lower.indexOf("статус") >= 0 ||
             lower == "/status" || lower == "status") {
      bot.sendMessage(chatId, telegramStatus(), "");
    }
    else if (command.indexOf("Статистика") >= 0 || lower.indexOf("статистика") >= 0 ||
             lower == "/stats") {
      bot.sendMessage(chatId, telegramStats(), "");
    }
    else if (command.indexOf("Ашу") >= 0 || lower == "/open" || lower == "открыть") {
      requestOpen(chatId);
    }
    else if (command.indexOf("Жабу") >= 0 || lower == "/close" || lower == "закрыть") {
      requestClose(chatId);
    }
    else if (command.indexOf("Тазалау") >= 0 || lower == "/clean" || lower == "вынос") {
      requestCleaning(chatId);
    }
    else if (command.indexOf("Тест") >= 0 || lower == "/test" || lower == "тест") {
      bot.sendMessage(chatId, sensorTestText(), "");
      if (!fireDetected) testReq = true;
    }
    else if (!isOwner(chatId)) {
      bot.sendMessage(chatId, "ℹ️ Баптауларды тек иесі өзгерте алады.", "");
    }
    else if (command.indexOf("Баптаулар") >= 0 || lower == "/settings" || lower == "настройки") {
      sendSettings(chatId);
    }
    else if (lower.startsWith("/setfull")) {
      int v = cmdNumber(command);
      if (v >= 50 && v <= 100) {
        fullPercentSet = v;
        if (warnPercent >= fullPercentSet) warnPercent = fullPercentSet - 10;
        saveSettings();
        bot.sendMessage(chatId, "✅ Толу шегі: " + String(v) + "%", "");
      } else bot.sendMessage(chatId, "Мысал: /setfull 90 (50–100)", "");
    }
    else if (lower.startsWith("/setwarn")) {
      int v = cmdNumber(command);
      if (v >= 10 && v < fullPercentSet) {
        warnPercent = v;
        warnMessageSent = false;
        saveSettings();
        bot.sendMessage(chatId, "✅ Ескерту шегі: " + String(v) + "%", "");
      } else bot.sendMessage(chatId,
        "Мысал: /setwarn 80 (10 мен " + String(fullPercentSet - 1) + " арасы)", "");
    }
    else if (lower.startsWith("/setopen")) {
      int v = cmdNumber(command);
      if (v >= 1 && v <= 30) {
        openSeconds = v;
        saveSettings();
        bot.sendMessage(chatId, "✅ Есік ашық тұрады: " + String(v) + " сек", "");
      } else bot.sendMessage(chatId, "Мысал: /setopen 5 (1–30 сек)", "");
    }
    else if (lower.startsWith("/sound")) {
      String a = cmdArg(lower);
      if (a == "on" || a == "off") {
        soundOn = (a == "on");
        if (!soundOn) stopBeep();
        saveSettings();
        bot.sendMessage(chatId,
          soundOn ? "🔊 Дыбыс қосылды" : "🔇 Дыбыс өшірілді (өрт дабылы бәрібір қосулы)", "");
      } else bot.sendMessage(chatId, "Мысал: /sound on немесе /sound off", "");
    }
    else if (lower.startsWith("/night")) {
      String a = cmdArg(lower);
      int sp = a.indexOf(' ');
      if (a == "off") {
        lockOn = false;
        saveSettings();
        bot.sendMessage(chatId, "🌙 Түнгі құлып өшірілді.", "");
      } else if (sp > 0) {
        String f = a.substring(0, sp), t = a.substring(sp + 1);
        f.trim(); t.trim();
        if (f.indexOf(':') < 0) f += ":00";
        if (t.indexOf(':') < 0) t += ":00";
        if (f.length() == 4) f = "0" + f;
        if (t.length() == 4) t = "0" + t;
        int fm = hhmm(f), tm2 = hhmm(t);
        if (f.length() == 5 && t.length() == 5 && fm < 1440 && tm2 < 1440 && fm != tm2) {
          lockOn = true; lockFrom = f; lockTo = t;
          saveSettings();
          bot.sendMessage(chatId, "🌙 Түнгі құлып: " + f + "–" + t +
            "\nБұл уақытта есік қолмен де, боттан да ашылмайды.\n"
            "🧹 Тазалау режимі мен өрт маңыздырақ.", "");
        } else bot.sendMessage(chatId, "Мысал: /night 23:00 07:00 немесе /night 22 7", "");
      } else bot.sendMessage(chatId, "Мысал: /night 23:00 07:00 немесе /night off", "");
    }
    else if (lower == "/reboot") {
      bot.sendMessage(chatId, "🔄 Плата қайта қосылуда… 20 секундтан кейін дайын болады.", "");
      rebootReq = true;
    }
    else if (lower == "/users") {
      sendUsers(chatId);
    }
    else if (lower.startsWith("/add")) {
      String id = cmdArg(command);
      if (id.length() > 0 && addSub(id)) {
        bot.sendMessage(chatId, "✅ Қосылды: " + id, "");
        sendMenu(id, "✅ Сізге рұқсат берілді!\nТөмендегі батырмаларды қолданыңыз.");
      } else bot.sendMessage(chatId, "Мысал: /add 123456789 (ең көбі 5 адам)", "");
    }
    else if (lower.startsWith("/del")) {
      String id = cmdArg(command);
      bot.sendMessage(chatId,
        removeSub(id) ? "🗑 Өшірілді: " + id : String("ℹ️ Табылмады. Мысал: /del 123456789"), "");
    }
  }
}

// ================= AUTOMATIC ALERTS =================
void checkTelegramAlerts() {
  if (WiFi.status() != WL_CONNECTED) return;

  unsigned long now = millis();

  // FIRE ALERT
  if (fireDetected) {
    if (!fireMessageSent ||
        now - lastFireMessage >= FIRE_INTERVAL) {

      if (sendTelegramMessage(
        "🚨🚨 ӨРТ АНЫҚТАЛДЫ!\n\n"
        "🔥 Қоқыс жәшігінде от бар!\n"
        "🔊 SOS дабылы қосылды!\n"
        "🚪 Есік ашылмайды!\n"
        "⚠️ Дереу тексеріңіз!"
      )) {
        fireMessageSent = true;
        lastFireMessage = millis();
      }
    }
  }
  else {
    if (fireMessageSent) {
      if (sendTelegramMessage(
        "✅ Өрт датчигі енді отты анықтамайды."
      )) {
        fireMessageSent = false;
      }
    }
  }

  // EARLY WARNING (e.g. 80%)
  if (distanceValid && !binFull) {
    if (fillPercent >= warnPercent && !warnMessageSent) {
      if (sendTelegramMessage(
        "⚠️ Қоқыс жәшігі " + String(fillPercent) + "% толды!\n"
        "♻️ Жақын арада босатыңыз."
      )) {
        warnMessageSent = true;
      }
    }
    else if (fillPercent < warnPercent - 10) {
      warnMessageSent = false;
    }
  }

  // FULL BIN ALERT
  if (distanceValid && binFull) {
    warnMessageSent = true;
    if (!fullMessageSent ||
        now - lastFullMessage >= FULL_INTERVAL) {

      String msg =
        "🗑⚠️ ҚОҚЫС ЖӘШІГІ ТОЛДЫ!\n\n"
        "📊 Толуы: " + String(fillPercent) + "%\n"
        "🚪 Есік ашылмайды!\n"
        "♻️ Қоқысты босатыңыз!";

      if (sendTelegramMessage(msg)) {
        fullMessageSent = true;
        lastFullMessage = millis();
      }
    }
  }
  else if (distanceValid && fullMessageSent) {
    if (sendTelegramMessage(
      "✅ Қоқыс жәшігі енді толы емес.\n"
      "📊 Толуы: " + String(fillPercent) + "%"
    )) {
      fullMessageSent = false;
    }
  }
}

// ================= CLOUD =================
void addAck(int id, bool ok, const String& msg) {
  if (cloudAcks.length()) cloudAcks += ",";
  cloudAcks += "{\"id\":" + String(id) + ",\"ok\":" + (ok ? "true" : "false") +
               ",\"msg\":\"" + msg + "\"}";
}

String selfTestLine() {
  String r = distanceValid
    ? "дальномер ок (" + String(distanceCM, 1) + " см)"
    : String("дальномер не отвечает");
  r += fireDetected ? " · огонь: ВИДИТ ПЛАМЯ" : " · огонь: норма";
  r += ", AO " + String(flameAnalog);
  r += irDetected ? " · ИК: видит руку" : " · ИК: свободно";
  r += (fireDetected || nightLocked) ? " · серво не проверялось" : " · серво: качнётся на 1,5 с";
  r += " · пищалка: короткий сигнал";
  r += " · Wi-Fi " + String(WiFi.RSSI()) + " dBm";
  String c = clockNow();
  r += c.length() ? " · время " + c : String(" · время не получено");
  return r;
}

// Site commands. The servo/buzzer are driven by loop(), so we only
// raise the same flags the Telegram buttons use.
void runCloudCommand(int id, const String& cmd) {
  if (cmd == "open") {
    if (fireDetected) {
      addAck(id, false, "огонь, крышка заблокирована");
    } else if (nightLocked) {
      statBlocked++;
      addAck(id, false, "ночная блокировка " + lockFrom + "-" + lockTo);
    } else {
      remoteOpenReq = true;
      addAck(id, true, binFull
        ? "открыта для очистки, закроется через 60 с"
        : "открыта, закроется через 60 с");
    }
  }
  else if (cmd == "close") {
    remoteCloseReq = true;
    addAck(id, true, "");
  }
  else if (cmd == "beep") {
    beepReq = true;
    addAck(id, true, "");
  }
  else if (cmd == "service_on") {
    if (fireDetected) addAck(id, false, "огонь, крышка заблокирована");
    else { cleaningReq = true; addAck(id, true, "крышка открыта, ждёт Готово"); }
  }
  else if (cmd == "service_off") {
    cleaningStopReq = true;
    addAck(id, true, "крышка закрыта, вывоз засчитан");
  }
  else if (cmd == "selftest") {
    addAck(id, true, selfTestLine());
    if (!fireDetected && !nightLocked) testReq = true;
  }
  else if (cmd == "reboot") {
    cloudRebootReq = true;
    addAck(id, true, "перезагружаюсь");
  }
  else if (cmd == "ota") {
    otaId = id;
  }
  else {
    addAck(id, false, "неизвестная команда");
  }
}

bool fireRecent() {
  return fireDetected || (lastFireMs && millis() - lastFireMs < 5000);
}

void sendToCloud() {
  if (WiFi.status() != WL_CONNECTED) return;
  static WiFiClientSecure client;      // kept open: no new TLS handshake each time
  static bool clientInit = false;
  if (!clientInit) { client.setInsecure(); clientInit = true; }
  HTTPClient http;
  http.setReuse(true);
  http.setTimeout(4000);
  if (!http.begin(client, CLOUD_URL)) return;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", CLOUD_KEY);

  String b = "{";
  b += "\"fill\":" + String(fillPercent);
  b += ",\"distance\":" + String(distanceValid ? distanceCM : -1, 1);
  b += ",\"sensor_ok\":" + String(distanceValid ? "true" : "false");
  b += ",\"fire\":" + String(fireRecent() ? "true" : "false");
  b += ",\"flame\":" + String(flameAnalog);
  b += ",\"door\":" + String(doorOpen ? "true" : "false");
  b += ",\"full\":" + String(binFull ? "true" : "false");
  b += ",\"warn\":" + String((fillPercent >= warnPercent && !binFull) ? "true" : "false");
  b += ",\"rssi\":" + String(WiFi.RSSI());
  b += ",\"uptime\":" + String(millis() / 1000);
  b += ",\"settings_ver\":" + String(cloudVer);
  b += ",\"settings\":{\"full_pct\":" + String(fullPercentSet) +
       ",\"warn_pct\":" + String(warnPercent) +
       ",\"open_sec\":" + String(openSeconds) +
       ",\"sound\":" + String(soundOn ? "true" : "false") +
       ",\"lock_on\":" + String(lockOn ? "true" : "false") +
       ",\"lock_from\":\"" + lockFrom + "\"" +
       ",\"lock_to\":\"" + lockTo + "\"}";
  b += ",\"stats\":{\"opens\":" + String(opensTotal) +
       ",\"fires\":" + String(statFires) +
       ",\"fulls\":" + String(statFulls) +
       ",\"blocked\":" + String(statBlocked) +
       ",\"empties\":" + String(statEmpties) + "}";
  b += ",\"service\":" + String(cleaningMode ? "true" : "false");
  b += ",\"locked\":" + String(nightLocked ? "true" : "false");
  b += ",\"fw\":\"" + String(FW_VERSION) + "\"";
  b += ",\"clock\":\"" + clockNow() + "\"";
  b += ",\"ack\":[" + cloudAcks + "]}";

  int code = http.POST(b);
  Serial.print("CLOUD "); Serial.println(code);

  if (code == 200) {
    cloudAcks = "";
    String resp = http.getString();
    JsonDocument doc;
    if (!deserializeJson(doc, resp)) {
      for (JsonObject c : doc["cmds"].as<JsonArray>()) {
        int id = c["id"] | 0;
        String cmd = c["cmd"] | "";
        Serial.println("CLOUD CMD: " + cmd);
        if (cmd == "ota") otaUrl = String((const char*)(c["url"] | ""));
        runCloudCommand(id, cmd);
      }
      if (doc["settings"].is<JsonObject>()) {
        JsonObject st = doc["settings"];
        int f = st["full_pct"] | fullPercentSet;
        int w = st["warn_pct"] | warnPercent;
        int o = st["open_sec"] | openSeconds;
        if (f >= 50 && f <= 100) fullPercentSet = f;
        if (w >= 10 && w < fullPercentSet) warnPercent = w;
        if (o >= 1 && o <= 30) openSeconds = o;
        soundOn = st["sound"] | soundOn;
        lockOn = st["lock_on"] | lockOn;
        String lf = st["lock_from"] | lockFrom.c_str();
        String lt = st["lock_to"] | lockTo.c_str();
        if (lf.length() == 5) lockFrom = lf;
        if (lt.length() == 5) lockTo = lt;
        if (!soundOn && beepMode != 3) stopBeep();
        cloudVer = doc["settings_ver"] | cloudVer;
        warnMessageSent = false;
        saveSettings();
        Serial.println("CLOUD: new settings applied");
      }
    }
  }
  http.end();

  if (code == 200 && cloudRebootReq) {   // confirmation already delivered
    Serial.println("REBOOT FROM SITE");
    delay(300);
    ESP.restart();
  }

  if (otaId && otaUrl.length() == 0) {
    addAck(otaId, false, "нет ссылки на прошивку");
    otaId = 0;
  }
  if (otaId && otaUrl.length()) {
    int id = otaId; String url = otaUrl; otaId = 0; otaUrl = "";
    WiFiClientSecure oc; oc.setInsecure();
    httpUpdate.rebootOnUpdate(false);
    Serial.println("OTA: " + url);
    motor.write(0);
    t_httpUpdate_return r = httpUpdate.update(oc, url);
    if (r == HTTP_UPDATE_OK) {
      addAck(id, true, "прошивка записана, перезагрузка");
      cloudRebootReq = true;
      sendToCloud();          // sends the ack and restarts
    } else {
      addAck(id, false, "ошибка " + String(httpUpdate.getLastError()));
    }
  }
}

// Separate task so the site and Telegram never block each other
void cloudTask(void* param) {
  unsigned long lastSend = 0;
  bool lastFire = false, lastDoor = false, lastService = false;
  int lastFill = -1;
  for (;;) {
    unsigned long now = millis();
    bool fireNow = fireRecent();
    bool changed =
      fireNow != lastFire || doorOpen != lastDoor ||
      cleaningMode != lastService || fillPercent != lastFill;
    if (lastSend == 0 || changed || now - lastSend >= CLOUD_INTERVAL) {
      lastSend = now;
      lastFire = fireNow;
      lastDoor = doorOpen;
      lastService = cleaningMode;
      lastFill = fillPercent;
      sendToCloud();
    }
    vTaskDelay(50 / portTICK_PERIOD_MS);
  }
}

// ================= TELEGRAM TASK (core 0) =================
void telegramTask(void* param) {
  bool commandsSet = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      if (!commandsSet) {
        commandsSet = bot.setMyCommands(
          "[{\"command\":\"start\",\"description\":\"Мәзір\"},"
          "{\"command\":\"status\",\"description\":\"Статус\"},"
          "{\"command\":\"stats\",\"description\":\"Статистика\"},"
          "{\"command\":\"open\",\"description\":\"Есікті ашу\"},"
          "{\"command\":\"close\",\"description\":\"Есікті жабу\"},"
          "{\"command\":\"settings\",\"description\":\"Баптаулар\"}]");
      }
      updateStatDay();
      checkTelegramAlerts();
      checkTelegram();
      if (rebootReq) {
        // confirm the /reboot message so it is not executed again after restart
        bot.getUpdates(bot.last_message_received + 1);
        Serial.println("REBOOT BY COMMAND");
        delay(500);
        ESP.restart();
      }
    }
    vTaskDelay(TELEGRAM_INTERVAL / portTICK_PERIOD_MS);
  }
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);
  prefsLock = xSemaphoreCreateMutex();
  loadSettings();

  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);
  pinMode(irPin, INPUT);
  pinMode(flameDO, INPUT);

  digitalWrite(buzzerPin, BUZZER_OFF);
  pinMode(buzzerPin, OUTPUT);
  buzzer(false);

  Wire.begin(21, 22);

  if (!display.begin(
    SSD1306_SWITCHCAPVCC, 0x3C
  )) {
    Serial.println("OLED ERROR!");
    while (true) delay(100);
  }

  motor.setPeriodHertz(50);
  motor.attach(servoPin, 500, 2400);
  motor.write(0);

  display.clearDisplay();
  display.setTextColor(WHITE);
  display.setTextSize(2);
  display.setCursor(10, 20);
  display.println("SMART BIN");
  display.display();

  delay(1000);

  for (int i = 0; i < 8; i++) {   // fill the distance filter
    readSensors();
    delay(60);
  }
  readyToOpen = !irDetected;

  Serial.println("SYSTEM STARTED!");

  // WIFI CONNECTION
  WiFi.mode(WIFI_STA);
  // Reason codes: 201 = network not found, 15/202/204 = usually wrong password
  WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t info) {
    Serial.printf("WIFI LOST, REASON %u\n", (unsigned)info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  telegramClient.setInsecure();
  telegramClient.setTimeout(2000);

  Serial.print("WIFI CONNECTING");

  unsigned long wifiStart = millis();

  while (
    WiFi.status() != WL_CONNECTED &&
    millis() - wifiStart < 8000
  ) {
    delay(200);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WIFI CONNECTED!");
    Serial.println(WiFi.localIP());
  }
  else {
    Serial.println("WIFI ERROR");
  }

  configTime(5 * 3600, 0, "pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname(OTA_HOST);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() {
    motor.write(0);
    display.clearDisplay();
    display.setTextSize(2);
    display.setCursor(10, 20);
    display.println("UPDATE...");
    display.display();
    Serial.println("OTA START");
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("OTA ERROR %u\n", e);
  });
  ArduinoOTA.begin();

  xTaskCreatePinnedToCore(
    telegramTask, "telegram", 16384, NULL, 1, NULL, 0
  );
  xTaskCreatePinnedToCore(
    cloudTask, "cloud", 12288, NULL, 1, NULL, 0
  );
}

// ================= LOOP =================
void loop() {
  ArduinoOTA.handle();
  unsigned long now = millis();

  if (now - lastLockCheck >= 1000) {
    lastLockCheck = now;
    nightLocked = isNightLocked();
  }

  // SENSOR UPDATE
  if (now - lastSensor >= 100) {
    lastSensor = now;
    readSensors();
  }

  // FIRE HAS HIGHEST PRIORITY
  if (fireDetected) {
    if (doorOpen) {
      closeDoor();
    }

    if (beepMode != 3) {
      startBeep(3);
      Serial.println("!!! ORT SHYQTY! SOS !!!");
    }
  }
  else {
    // Fire ended
    if (beepMode == 3) {
      stopBeep();
      Serial.println("ORT SONDY. SOS TOQTADY.");
    }

    // Telegram requests
    if (remoteOpenReq) {
      remoteOpenReq = false;
      if (!nightLocked) openDoorRemote();
    }
    if (remoteCloseReq) {
      remoteCloseReq = false;
      if (doorOpen) closeDoor();
    }
    if (cleaningReq) {
      cleaningReq = false;
      openDoorRemote();
      cleaningMode = true;
      Serial.println(">>> TAZALAU REZHIMI");
    }
    if (cleaningStopReq) {
      cleaningStopReq = false;
      if (cleaningMode) {
        statEmpties++;
        saveSettings();
      }
      if (doorOpen) closeDoor();
      cleaningMode = false;
    }

    // Night lock closes the door (cleaning and test are allowed)
    if (nightLocked && doorOpen && !cleaningMode && !testMode) {
      closeDoor();
    }
    if (testReq) {
      testReq = false;
      if (!doorOpen) {
        motor.write(90);
        doorOpen = true;
        remoteOpen = false;
        testMode = true;
        openTime = millis();
        beepMode = 1; beepStep = 0; beepTime = millis(); buzzer(true);
        Serial.println(">>> SERVO TEST");
      }
    }

    // Close if bin is full (remote open is allowed for emptying)
    if (binFull && doorOpen && !remoteOpen) {
      closeDoor();
    }

    // Auto close
    unsigned long openLimit =
      testMode ? 1500UL :
      cleaningMode ? CLEANING_MS :
      remoteOpen ? REMOTE_OPEN_MS : (unsigned long)openSeconds * 1000UL;
    if (doorOpen && now - openTime >= openLimit) {
      closeDoor();
    }

    // Reset IR
    if (!irDetected) {
      readyToOpen = true;
      showFullWarning = false;
    }

    // IR DETECTION
    if (irDetected && readyToOpen && !doorOpen) {
      readyToOpen = false;

      if (!distanceValid) {
        Serial.println("DISTANCE SENSOR ERROR");
      }
      else if (binFull) {
        showFullWarning = true;
        statBlocked++;
        startBeep(2);

        Serial.println(
          "!!! TOLDY! ESIK ASHYLMAIDY !!!"
        );
      }
      else if (nightLocked) {
        statBlocked++;
        startBeep(2);
        Serial.println("!!! TUNGI QULYP: ESIK ASHYLMAIDY !!!");
      }
      else {
        openDoor();
      }
    }
  }

  // Remote requests are ignored while fire
  if (fireDetected) {
    remoteOpenReq = false;
    remoteCloseReq = false;
    cleaningReq = false;
    testReq = false;
  }

  // Long beep from the site (sounds even if sound is off)
  if (beepReq) {
    beepReq = false;
    if (beepMode != 3) {
      beepMode = 2;
      beepStep = 0;
      beepTime = millis();
      buzzer(true);
    }
  }

  if (fireDetected) lastFireMs = millis();
  if (fireDetected && !prevFireStat) statFires++;
  prevFireStat = fireDetected;

  // STATISTICS: bin became full
  if (distanceValid && binFull && !prevBinFull) {
    statFulls++;
    fullToday++;
    lastFullTime = timeNow();
  }
  if (distanceValid) prevBinFull = binFull;

  // ORIGINAL BUZZER
  updateBuzzer();

  // ORIGINAL FIRE BLINK
  if (now - lastBlink >= 400) {
    lastBlink = now;
    blinkVisible = !blinkVisible;
  }

  // ORIGINAL OLED
  if (now - lastOLED >= 200) {
    lastOLED = now;
    updateOLED();
  }

  // ORIGINAL SERIAL
  if (now - lastSerial >= 500) {
    lastSerial = now;
    printStatus();
  }

  // WIFI RECONNECT
  if (
    WiFi.status() != WL_CONNECTED &&
    now - lastWiFiReconnect >= 10000
  ) {
    lastWiFiReconnect = now;
    WiFi.reconnect();
  }

  // TELEGRAM runs in its own task (telegramTask), so it never blocks
  // the buzzer, servo and sensors here.
}
