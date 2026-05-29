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

bool ThingSpeakClient::send(float dist_cm, float distMax) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;
    if (_lastSendMs > 0 && millis() - _lastSendMs < RATE_LIMIT_MS) return false;

    esp_task_wdt_reset();

    float altura = constrain(distMax - dist_cm, 0.0f, distMax);

    String url = String("https://api.thingspeak.com/update?api_key=") + _apiKey
        + "&field1=" + String(altura, 1);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(2);
    HTTPClient http;
    http.setTimeout(2000);
    if (!http.begin(client, url)) return false;
    esp_task_wdt_reset();
    int code = http.GET();
    http.end();

    Serial.print("ThingSpeak HTTP="); Serial.println(code);
    if (code > 0 && code < 400) {
        _lastSendMs = millis();
        return true;
    }
    return false;
}
