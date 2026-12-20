// Скопируйте в secrets.h и заполните. secrets.h в репозиторий не попадает.
#pragma once
const char* WIFI_SSID = "your-wifi";
const char* WIFI_PASSWORD = "your-password";

#define BOT_TOKEN "replace-with-token-from-BotFather"
#define CHAT_ID "your-telegram-id"

// Ключ платы: то же значение, что DEVICE_KEY в Vercel (TF_VAR_device_key).
const char* CLOUD_KEY = "your-device-key";
// Пароль для заливки прошивки по Wi-Fi из Arduino IDE.
const char* OTA_PASS = "your-ota-password";
