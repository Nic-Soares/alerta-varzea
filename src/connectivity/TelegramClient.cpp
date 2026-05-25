#include "connectivity/TelegramClient.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

void TelegramClient::configure(const char* token, const char* chatId) {
    strncpy(_token,  token,  sizeof(_token)  - 1);
    strncpy(_chatId, chatId, sizeof(_chatId) - 1);
    _token[sizeof(_token) - 1]   = '\0';
    _chatId[sizeof(_chatId) - 1] = '\0';
}

bool TelegramClient::hasCredentials() const {
    return _token[0] != '\0' && _chatId[0] != '\0';
}

bool TelegramClient::sendMessage(const String& text) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;

    esp_task_wdt_reset();

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(4); // 4 seconds timeout for socket

    HTTPClient http;
    http.setTimeout(4000); // 4000 milliseconds timeout for HTTP
    String url = String("https://api.telegram.org/bot") + _token + "/sendMessage";
    if (!http.begin(client, url)) return false;

    http.addHeader("Content-Type", "application/json");

    String escaped = text;
    escaped.replace("\\", "\\\\");
    escaped.replace("\"", "\\\"");
    String body = String("{\"chat_id\":\"") + _chatId + "\",\"text\":\"" + escaped + "\"}";

    int code = http.POST(body);
    http.end();

    Serial.print("Telegram HTTP="); Serial.println(code);
    return code > 0 && code < 400;
}
