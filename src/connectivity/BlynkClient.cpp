#include "connectivity/BlynkClient.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

void BlynkClient::configure(const char* token) {
    strncpy(_token, token, sizeof(_token) - 1);
    _token[sizeof(_token) - 1] = '\0';
}

bool BlynkClient::hasCredentials() const { return _token[0] != '\0'; }

String BlynkClient::direcionamentoText(float taxa, float projecaoMin) {
    if (fabsf(taxa) < 0.5f) return "Estavel";
    if (taxa > 0.0f && projecaoMin > 0.0f) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Subindo %.1fcm/min | Risco em %dmin", taxa, (int)projecaoMin);
        return buf;
    }
    if (taxa > 0.0f) {
        char buf[48];
        snprintf(buf, sizeof(buf), "Subindo %.1fcm/min", taxa);
        return buf;
    }
    // taxa < 0
    char buf[48];
    snprintf(buf, sizeof(buf), "Baixando %.1fcm/min", fabsf(taxa));
    return buf;
}

int BlynkClient::riscoValue(SystemState s) {
    if (s == NORMAL)  return 0;
    if (s == ATENCAO) return 50;
    return 100;
}

static String urlEncode(const String& s) {
    String out;
    out.reserve(s.length() * 2);
    for (char c : s) {
        if (isAlphaNumeric(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += c;
        } else {
            char buf[4];
            snprintf(buf, sizeof(buf), "%%%02X", (uint8_t)c);
            out += buf;
        }
    }
    return out;
}

bool BlynkClient::updateData(float dist_cm, float distMax, float taxa, float projecaoMin) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;

    esp_task_wdt_reset();

    float altura = constrain(distMax - dist_cm, 0.0f, distMax);
    String dir   = urlEncode(direcionamentoText(taxa, projecaoMin));

    String url = String("https://blynk.cloud/external/api/batch/update?token=") + _token
        + "&V0=" + String(altura, 1)
        + "&V4=" + dir;

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(2);
    HTTPClient http;
    http.setTimeout(2000);
    if (!http.begin(client, url)) return false;
    esp_task_wdt_reset();
    int code = http.GET();
    http.end();
    Serial.print("Blynk data HTTP="); Serial.println(code);
    return code > 0 && code < 400;
}

bool BlynkClient::updateStatus(SystemState state, bool boiaOk, bool sensorOk) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;

    bool changed = !_statusSynced
        || state    != _lastState
        || boiaOk   != _lastBoiaOk
        || sensorOk != _lastSensorOk;

    if (!changed) return true;

    esp_task_wdt_reset();

    String url = String("https://blynk.cloud/external/api/batch/update?token=") + _token
        + "&V2=" + String(riscoValue(state))
        + "&V7=" + String(boiaOk   ? 255 : 0)
        + "&V8=" + String(sensorOk ? 255 : 0);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(2);
    HTTPClient http;
    http.setTimeout(2000);
    if (!http.begin(client, url)) return false;
    esp_task_wdt_reset();
    int code = http.GET();
    http.end();
    Serial.print("Blynk status HTTP="); Serial.println(code);
    if (code > 0 && code < 400) {
        _lastState    = state;
        _lastBoiaOk   = boiaOk;
        _lastSensorOk = sensorOk;
        _statusSynced = true;
        return true;
    }
    return false;
}
