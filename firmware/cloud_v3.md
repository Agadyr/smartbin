# SB-0001: новые функции без новых деталей (версия 3)

Дополняет версию 2 (`esp32_cloud_snippet.md`, она уже залита: команды open/close/beep и настройки работают).
Сайт и сервер для всего ниже уже готовы: https://smartbin-azure.vercel.app/cloud/#bin

Что добавляется:
1. **Вынос мусора**: команды `service_on` / `service_off`. Крышка держится открытой до «Готово», даже если урна полная. «Готово» закрывает крышку и считает вывоз (`stats.empties`).
2. **Ночная блокировка**: настройки `lock_on`, `lock_from`, `lock_to` (строки "HH:MM", время Алматы, UTC+5). В это время крышка не открывается ни рукой, ни с сайта. Огонь и вынос мусора важнее блокировки.
3. **Тест датчиков**: команда `selftest`. Ответ в `ack.msg` одной строкой, сайт его показывает.
4. **Перезагрузка**: команда `reboot`. Плата сначала отправляет подтверждение, потом перезагружается.
5. **Прошивка по воздуху**: команда `ota` с полем `url` (прямая ссылка на `.bin`), плюс ArduinoOTA для заливки из Arduino IDE по Wi-Fi.
6. Прогноз заполнения считает сам сайт, плате ничего делать не нужно.

Новые поля в пакете платы: `service`, `locked`, `fw`, `clock`, `stats.empties`, `settings.lock_on/lock_from/lock_to`.

---

## 1. Include и переменные (добавить к версии 2)

```cpp
#include <HTTPUpdate.h>
#include <ArduinoOTA.h>
#include <time.h>

const char* FW_VERSION = "smartbin-1.3";

bool cfgLockOn = false;
String cfgLockFrom = "23:00";
String cfgLockTo   = "07:00";

bool serviceMode = false;      // «Вынос мусора»
bool nightLocked = false;
unsigned long statEmpties = 0;

bool rebootPending = false;
String otaUrl = "";
int otaId = 0;
unsigned long lastLockCheck = 0;
```

В `setup()`, где читаются `prefs` (версия 2), добавить:

```cpp
  cfgLockOn   = prefs.getBool("lockOn", false);
  cfgLockFrom = prefs.getString("lockFrom", "23:00");
  cfgLockTo   = prefs.getString("lockTo", "07:00");
  statEmpties = prefs.getULong("empties", 0);
```

В `setup()` после успешного подключения к Wi-Fi:

```cpp
  configTime(5 * 3600, 0, "pool.ntp.org", "time.google.com");   // Алматы, UTC+5

  ArduinoOTA.setHostname("SmartBin-SB0001");
  ArduinoOTA.setPassword(OTA_PASS);       // из secrets.h, пароль для заливки из Arduino IDE по сети
  ArduinoOTA.begin();
```

## 2. Ночная блокировка

```cpp
int hhmm(const String& s) { return s.substring(0, 2).toInt() * 60 + s.substring(3, 5).toInt(); }

String clockNow() {
  struct tm t;
  if (!getLocalTime(&t, 50)) return "";
  char b[6]; snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  return String(b);
}

bool isLockTime() {
  if (!cfgLockOn) return false;
  struct tm t;
  if (!getLocalTime(&t, 50)) return false;           // время ещё не получено: не блокируем
  int now = t.tm_hour * 60 + t.tm_min, a = hhmm(cfgLockFrom), b = hhmm(cfgLockTo);
  return a <= b ? (now >= a && now < b) : (now >= a || now < b);   // через полночь
}
```

## 3. Правки в `loop()` и `openDoor()`

- Раз в секунду: `if (now - lastLockCheck >= 1000) { lastLockCheck = now; nightLocked = isLockTime(); }`
- Первой строкой `loop()`: `ArduinoOTA.handle();`
- В `openDoor()` в начале: `if (nightLocked && !serviceMode) { statBlocked++; return; }`
- Автозакрытие по таймеру и закрытие при полной урне не должны срабатывать в режиме выноса:
  ```cpp
  if (binFull && doorOpen && !serviceMode) closeDoor();
  if (doorOpen && !serviceMode && now - openTime >= (unsigned long)cfgOpenSec * 1000) closeDoor();
  if (nightLocked && doorOpen && !serviceMode) closeDoor();
  ```
- В ветке огня (`if (fireDetected)`) добавить `serviceMode = false;`: огонь важнее выноса, крышка закрывается.
- ИК-ветка: если `nightLocked`, крышку не открывать (можно короткий сигнал `startBeep(2)` и `statBlocked++`).

## 4. Новые команды: дописать в `runCloudCommand()` (из версии 2)

```cpp
  } else if (cmd == "service_on") {
    if (fireDetected) { addAck(id, false, "огонь, крышка заблокирована"); return; }
    serviceMode = true;
    motor.write(90); doorOpen = true; openTime = millis();
    addAck(id, true, "крышка открыта, ждёт «Готово»");
  } else if (cmd == "service_off") {
    if (serviceMode) { statEmpties++; prefs.putULong("empties", statEmpties); }
    serviceMode = false;
    closeDoor();
    addAck(id, true, "крышка закрыта, вывоз засчитан");
  } else if (cmd == "selftest") {
    addAck(id, true, selfTest().c_str());
  } else if (cmd == "reboot") {
    rebootPending = true;
    addAck(id, true, "перезагружаюсь");
  } else if (cmd == "ota") {
    otaId = id;   // ссылку берём в sendToCloud(), см. ниже
```

Строку с `"неизвестная команда"` оставить последней веткой `else`.

`msg` в `addAck` может содержать кавычки только экранированными; в тексте ниже их нет.

```cpp
String selfTest() {
  String r = "";
  float d1 = readDistance(); delay(60); float d2 = readDistance(); delay(60); float d3 = readDistance();
  int ok = (d1 > 0) + (d2 > 0) + (d3 > 0);
  r += ok == 3 ? "дальномер ок (" + String(d3, 1) + " см)" : "дальномер: " + String(ok) + " из 3 замеров";
  r += digitalRead(flameDO) == FIRE_ACTIVE ? " · огонь: ВИДИТ ПЛАМЯ" : " · огонь: норма";
  r += ", AO " + String(analogRead(flameAO));
  r += digitalRead(irPin) == IR_ACTIVE ? " · ИК: видит руку" : " · ИК: свободно";
  if (!doorOpen && !fireDetected && !nightLocked) { motor.write(25); delay(350); motor.write(0); r += " · серво ок"; }
  startBeep(1); r += " · пищалка ок";
  r += " · Wi-Fi " + String(WiFi.RSSI()) + " dBm";
  r += clockNow().length() ? " · время " + clockNow() : " · время не получено";
  return r;
}
```

## 5. Правки в `sendToCloud()` (из версии 2)

В JSON пакета добавить:

```cpp
  b += ",\"service\":" + String(serviceMode ? "true" : "false");
  b += ",\"locked\":" + String(nightLocked ? "true" : "false");
  b += ",\"fw\":\"" + String(FW_VERSION) + "\"";
  b += ",\"clock\":\"" + clockNow() + "\"";
```

В `settings` добавить `,"lock_on":..,"lock_from":"HH:MM","lock_to":"HH:MM"`, в `stats` добавить `,"empties":` + `String(statEmpties)`.

При разборе ответа, в цикле по `cmds`, для `ota` сохранить ссылку:

```cpp
      for (JsonObject c : doc["cmds"].as<JsonArray>()) {
        String cmd = String((const char*)(c["cmd"] | ""));
        if (cmd == "ota") otaUrl = String((const char*)(c["url"] | ""));
        runCloudCommand(c["id"] | 0, cmd);
      }
```

При применении настроек добавить:

```cpp
        cfgLockOn   = s["lock_on"] | cfgLockOn;
        cfgLockFrom = String((const char*)(s["lock_from"] | cfgLockFrom.c_str()));
        cfgLockTo   = String((const char*)(s["lock_to"]   | cfgLockTo.c_str()));
        prefs.putBool("lockOn", cfgLockOn); prefs.putString("lockFrom", cfgLockFrom); prefs.putString("lockTo", cfgLockTo);
```

В самом конце `sendToCloud()`, после `http.end();`:

```cpp
  if (code == 200 && rebootPending) { delay(300); ESP.restart(); }   // подтверждение уже ушло

  if (otaId && otaUrl.length()) {
    int id = otaId; String url = otaUrl; otaId = 0; otaUrl = "";
    WiFiClientSecure oc; oc.setInsecure();
    httpUpdate.rebootOnUpdate(false);
    Serial.println("OTA: " + url);
    t_httpUpdate_return r = httpUpdate.update(oc, url);
    if (r == HTTP_UPDATE_OK) {
      addAck(id, true, "прошивка записана, перезагрузка");
      rebootPending = true;
      sendToCloud();          // отправит подтверждение и перезагрузит плату
    } else {
      addAck(id, false, ("ошибка " + String(httpUpdate.getLastError())).c_str());
    }
  }
```

## Проверка

- Serial: `CLOUD 200`, в пакете на `/api/live` появились `fw`, `clock`, `service`, `locked`.
- Сайт → «Вынос мусора»: крышка открывается и не закрывается сама, кнопка меняется на «Готово, закрыть».
- «Тест датчиков»: под командой появляется строка с результатами.
- Ночная блокировка: включить на ближайшие 2 минуты, проверить, что рука не открывает крышку, а в «Режиме» сайт пишет «ночь, закрыто».
- «Перезагрузка» (нажать два раза): в журнале «Плата перезагрузилась, прошивка smartbin-1.3».
- OTA: Arduino IDE → Скетч → Экспорт бинарного файла, выложить `.bin` по прямой ссылке (например GitHub Releases), вставить ссылку на сайте.
