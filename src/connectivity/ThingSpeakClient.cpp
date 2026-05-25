#include "connectivity/ThingSpeakClient.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

void ThingSpeakClient::configure(const char* apiKey, const char* channel) {
    strncpy(_apiKey,   apiKey,   sizeof(_apiKey)   - 1);
    strncpy(_channel,  channel,  sizeof(_channel)  - 1);
    _apiKey[sizeof(_apiKey) - 1]   = '\0';
    _channel[sizeof(_channel) - 1] = '\0';
}

bool ThingSpeakClient::hasCredentials() const { return _apiKey[0] != '\0'; }

bool ThingSpeakClient::send(float dist_cm, SystemState state) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;
    if (millis() - _lastSendMs < RATE_LIMIT_MS) return false;

    esp_task_wdt_reset();

    int stCode = (state == ATENCAO) ? 1 : (state == RISCO) ? 2 : 0;

    String url = String("https://api.thingspeak.com/update?api_key=") + _apiKey
        + "&field1=" + String(dist_cm < 0.0f ? 0.0f : dist_cm, 1)
        + "&field2=" + String(stCode);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(4);
    HTTPClient http;
    http.setTimeout(4000);
    if (!http.begin(client, url)) return false;
    int code = http.GET();
    http.end();

    Serial.print("ThingSpeak HTTP="); Serial.println(code);
    if (code > 0 && code < 400) {
        _lastSendMs = millis();
        return true;
    }
    return false;
}
