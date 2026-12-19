#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>

// ========== WIFI / TELEGRAM ==========
// Wi-Fi, токен Telegram-бота и ключ платы лежат в secrets.h (файл в .gitignore).
// Скопируйте secrets.example.h в secrets.h и впишите свои значения.
#include "secrets.h"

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

void readSensors() {
  float cm = readDistance();

  distanceValid = (cm > 0);

  if (distanceValid) {
    distanceCM = cm;

    float percent =
      (EMPTY_CM - cm) * 100.0 /
      (EMPTY_CM - FULL_CM);

    fillPercent = constrain(
      (int)round(percent), 0, 100
    );

    binFull = (fillPercent >= FULL_PERCENT);
  }
  else {
    distanceCM = -1;
  }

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
  openTime = millis();

  startBeep(1);

  Serial.println(">>> ESIK ASHYLDY: 90 GRADUS");
  Serial.println(">>> BUZZER: 2 QYSQA DYBYS");
}

void closeDoor() {
  motor.write(0);
  doorOpen = false;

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

// ================= TELEGRAM STATUS =================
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

// ================= TELEGRAM SEND =================
bool sendTelegramMessage(String message) {
  if (WiFi.status() != WL_CONNECTED) return false;

  bool sent = bot.sendMessage(CHAT_ID, message, "");

  Serial.println(
    sent ? "TELEGRAM SENT" : "TELEGRAM ERROR"
  );

  return sent;
}

// ================= TELEGRAM COMMAND =================
void checkTelegram() {
  if (WiFi.status() != WL_CONNECTED) return;

  int newMessages = bot.getUpdates(
    bot.last_message_received + 1
  );

  for (int i = 0; i < newMessages; i++) {
    String chatId = bot.messages[i].chat_id;
    String command = bot.messages[i].text;

    if (chatId != String(CHAT_ID)) continue;

    command.trim();

    if (
      command == "Статус" ||
      command == "статус" ||
      command == "/status" ||
      command == "Status" ||
      command == "status"
    ) {
      bot.sendMessage(chatId, telegramStatus(), "");
    }
    else if (command == "/start") {
      bot.sendMessage(
        chatId,
        "🤖 Ақылды қоқыс жәшігі іске қосылды!\n"
        "Статус немесе /status деп жазыңыз.",
        ""
      );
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

  // FULL BIN ALERT
  if (distanceValid && binFull) {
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

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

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

  readSensors();
  readyToOpen = !irDetected;

  Serial.println("SYSTEM STARTED!");

  // WIFI CONNECTION
  WiFi.mode(WIFI_STA);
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
}

// ================= LOOP =================
void loop() {
  unsigned long now = millis();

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

    // Close if bin is full
    if (binFull && doorOpen) {
      closeDoor();
    }

    // Close after 3 seconds
    if (doorOpen && now - openTime >= 3000) {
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
        startBeep(2);

        Serial.println(
          "!!! TOLDY! ESIK ASHYLMAIDY !!!"
        );
      }
      else {
        openDoor();
      }
    }
  }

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

  // TELEGRAM
  if (
    WiFi.status() == WL_CONNECTED &&
    now - lastTelegramCheck >= TELEGRAM_INTERVAL
  ) {
    lastTelegramCheck = now;

    checkTelegramAlerts();
    checkTelegram();
  }
}
