# SB-0001 ↔ SmartBin Cloud: данные, команды и настройки (версия 2)

Сайт: https://smartbin-azure.vercel.app/cloud/ → «Карточка урны» → SB-0001 → «Пульт стенда».
Сервер проверен 2026-11-30: команды, подтверждения и настройки проходят полный круг.
Эта версия **заменяет** первую (простую `sendToCloud`). Ключ устройства тот же, что уже стоит в `CLOUD_KEY`.

## Как это работает

1. Плата раз в 3 секунды делает `POST /api/live` (заголовок `X-Device-Key`) со своим состоянием.
2. В ответе сервер отдаёт команды, нажатые на сайте, и новые настройки, если их меняли:
   ```json
   {"ok":true,"cmds":[{"id":7,"cmd":"open"}],"settings_ver":3,
    "settings":{"full_pct":90,"warn_pct":70,"open_sec":5,"sound":false}}
   ```
   `cmd` бывает `open`, `close`, `beep`. Поле `settings` приходит только когда версия на плате отличается.
3. Плата выполняет команды и в следующем пакете подтверждает их: `"ack":[{"id":7,"ok":true}]` или `{"id":7,"ok":false,"msg":"урна полная"}`. Команду без ответа за 60 с сайт пометит «плата не ответила».
4. Плата применяет настройки, запоминает `settings_ver` и шлёт его обратно вместе с текущими значениями. Сайт показывает «Плата работает с этими настройками».

## Что поменять в скетче

Имена ниже взяты из `univertelegram_copy_20261025022332.ino`. Если вы их переименовали, подставьте свои.

### 1. Настройки вместо констант

```cpp
#include <HTTPClient.h>
#include <Preferences.h>          // чтобы настройки пережили перезагрузку

const char* CLOUD_URL = "https://smartbin-azure.vercel.app/api/live";
const char* CLOUD_KEY = "...";    // тот же ключ, что уже стоит
const unsigned long CLOUD_INTERVAL = 3000;
unsigned long lastCloudSend = 0;
bool lastCloudFire = false;

// было: const int FULL_PERCENT = 95;  и  3000 мс в loop()
int  cfgFullPct = 95;    // порог «полная»
int  cfgWarnPct = 80;    // порог «скоро полная»
int  cfgOpenSec = 3;     // сколько секунд крышка открыта
bool cfgSound   = true;  // звук пищалки (SOS при огне звучит всегда)
int  cfgVer     = 0;     // версия настроек с сайта
Preferences prefs;

// статистика с момента включения
unsigned long statOpens = 0, statFires = 0, statFulls = 0, statBlocked = 0;
bool prevFire = false, prevFull = false;

String cloudAcks = "";   // подтверждения команд для следующего пакета
```

- В `readSensors()`: `binFull = (fillPercent >= cfgFullPct);` вместо `FULL_PERCENT`.
- В `loop()`: `if (doorOpen && now - openTime >= (unsigned long)cfgOpenSec * 1000)` вместо `3000`.
- В `buzzer(bool on)`: первой строкой `if (on && !cfgSound && beepMode != 3) on = false;` (SOS не глушится).
- В `openDoor()` после `doorOpen = true;` добавить `statOpens++;`.
- В ветке IR, где `binFull` и крышка не открывается, добавить `statBlocked++;`.
- В `loop()` после `readSensors()`:
  ```cpp
  if (fireDetected && !prevFire) statFires++;
  if (binFull && !prevFull) statFulls++;
  prevFire = fireDetected; prevFull = binFull;
  ```
- В `setup()` после `Serial.begin`:
  ```cpp
  prefs.begin("smartbin", false);
  cfgFullPct = prefs.getInt("full", 95);
  cfgWarnPct = prefs.getInt("warn", 80);
  cfgOpenSec = prefs.getInt("open", 3);
  cfgSound   = prefs.getBool("sound", true);
  cfgVer     = prefs.getInt("ver", 0);
  ```

### 2. Обмен с сервером (перед `loop()`)

```cpp
void addAck(int id, bool ok, const char* msg) {
  if (cloudAcks.length()) cloudAcks += ",";
  cloudAcks += "{\"id\":" + String(id) + ",\"ok\":" + (ok ? "true" : "false") + ",\"msg\":\"" + msg + "\"}";
}

void runCloudCommand(int id, const String& cmd) {
  if (cmd == "open") {
    if (fireDetected)        addAck(id, false, "огонь, крышка заблокирована");
    else if (binFull)        { statBlocked++; addAck(id, false, "урна полная"); }
    else if (!distanceValid) addAck(id, false, "ошибка датчика расстояния");
    else { openDoor(); addAck(id, true, ""); }
  } else if (cmd == "close") {
    if (doorOpen) closeDoor();
    addAck(id, true, "");
  } else if (cmd == "beep") {
    startBeep(2);            // длинный сигнал, звучит даже при выключенном звуке
    addAck(id, true, "");
  } else {
    addAck(id, false, "неизвестная команда");
  }
}

void sendToCloud() {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(client, CLOUD_URL)) return;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", CLOUD_KEY);

  String b = "{";
  b += "\"fill\":" + String(fillPercent);
  b += ",\"distance\":" + String(distanceValid ? distanceCM : -1, 1);
  b += ",\"sensor_ok\":" + String(distanceValid ? "true" : "false");
  b += ",\"fire\":" + String(fireDetected ? "true" : "false");
  b += ",\"flame\":" + String(flameAnalog);
  b += ",\"door\":" + String(doorOpen ? "true" : "false");
  b += ",\"full\":" + String(binFull ? "true" : "false");
  b += ",\"warn\":" + String((fillPercent >= cfgWarnPct && !binFull) ? "true" : "false");
  b += ",\"rssi\":" + String(WiFi.RSSI());
  b += ",\"uptime\":" + String(millis() / 1000);
  b += ",\"settings_ver\":" + String(cfgVer);
  b += ",\"settings\":{\"full_pct\":" + String(cfgFullPct) + ",\"warn_pct\":" + String(cfgWarnPct) +
       ",\"open_sec\":" + String(cfgOpenSec) + ",\"sound\":" + (cfgSound ? "true" : "false") + "}";
  b += ",\"stats\":{\"opens\":" + String(statOpens) + ",\"fires\":" + String(statFires) +
       ",\"fulls\":" + String(statFulls) + ",\"blocked\":" + String(statBlocked) + "}";
  b += ",\"ack\":[" + cloudAcks + "]}";

  int code = http.POST(b);
  Serial.print("CLOUD "); Serial.println(code);
  if (code == 200) {
    cloudAcks = "";                               // подтверждения доставлены
    String resp = http.getString();
    JsonDocument doc;                             // ArduinoJson 7. Для версии 6: DynamicJsonDocument doc(1024);
    if (!deserializeJson(doc, resp)) {
      for (JsonObject c : doc["cmds"].as<JsonArray>()) runCloudCommand(c["id"] | 0, String((const char*)(c["cmd"] | "")));
      if (doc["settings"].is<JsonObject>()) {     // для v6: if (!doc["settings"].isNull())
        JsonObject s = doc["settings"];
        cfgFullPct = s["full_pct"] | cfgFullPct;
        cfgWarnPct = s["warn_pct"] | cfgWarnPct;
        cfgOpenSec = s["open_sec"] | cfgOpenSec;
        cfgSound   = s["sound"]    | cfgSound;
        cfgVer     = doc["settings_ver"] | cfgVer;
        prefs.putInt("full", cfgFullPct); prefs.putInt("warn", cfgWarnPct);
        prefs.putInt("open", cfgOpenSec); prefs.putBool("sound", cfgSound); prefs.putInt("ver", cfgVer);
        binFull = distanceValid && fillPercent >= cfgFullPct;
        Serial.println("CLOUD: новые настройки применены");
      }
    }
  }
  http.end();
}
```

### 3. В `loop()`, рядом с Telegram (заменяет прежний вызов)

```cpp
  if (WiFi.status() == WL_CONNECTED &&
      (now - lastCloudSend >= CLOUD_INTERVAL || fireDetected != lastCloudFire)) {
    lastCloudSend = now;
    lastCloudFire = fireDetected;
    sendToCloud();
  }
```

### 4. Для Telegram (по желанию)

Порог «скоро полная» теперь есть на плате (`cfgWarnPct`). Можно отправлять в бот предупреждение, когда `fillPercent >= cfgWarnPct && !binFull`, а в ответе на «Статус» показывать текущие настройки.

## Проверка

- Serial: `CLOUD 200` каждые 3 секунды.
- На сайте нажать «Подать сигнал»: через 3–5 секунд пищит плата, у команды статус «выполнено».
- Поменять «Крышка открыта, секунд» на 5 и сохранить: появится «✓ Плата работает с этими настройками», крышка держится 5 секунд.
