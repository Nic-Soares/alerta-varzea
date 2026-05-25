#include "connectivity/BlynkClient.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

String BlynkClient::stateText(SystemState s) {
    switch (s) {
        case NORMAL:  return "NORMAL";
        case ATENCAO: return "ATENCAO";
        case RISCO:   return "RISCO";
        default:      return "STANDBY";
    }
}

int BlynkClient::stateCode(SystemState s) {
    switch (s) {
        case NORMAL:  return 0;
        case ATENCAO: return 1;
        case RISCO:   return 2;
        default:      return -1;
    }
}

void BlynkClient::configure(const char* token) {
    strncpy(_token, token, sizeof(_token) - 1);
    _token[sizeof(_token) - 1] = '\0';
}

bool BlynkClient::hasCredentials() const { return _token[0] != '\0'; }

bool BlynkClient::updateAll(SystemState state, float dist_cm, float taxa, float projecaoMin,
                             bool wifiOk, bool boiaOk, bool sensorOk) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;

    esp_task_wdt_reset();

    String projecaoStr;
    if (taxa < 0.0f)        projecaoStr = "Baixando";
    else if (projecaoMin > 0) projecaoStr = "Risco em ~" + String((int)projecaoMin) + " min";
    else                    projecaoStr = "Estavel";

    unsigned long sec = millis() / 1000UL;

    String url = String("https://blynk.cloud/external/api/update?token=") + _token
        + "&V0=" + String(dist_cm < 0.0f ? 0.0f : dist_cm, 1)
        + "&V1=" + String(stateCode(state))
        + "&V2=" + stateText(state)
        + "&V3=" + String(taxa, 1)
        + "&V4=" + projecaoStr
        + "&V5=" + String(sec) + "s"
        + "&V6=" + String(wifiOk   ? 255 : 0)
        + "&V7=" + String(boiaOk   ? 255 : 0)
        + "&V8=" + String(sensorOk ? 255 : 0);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(4);
    HTTPClient http;
    http.setTimeout(4000);
    if (!http.begin(client, url)) return false;
    int code = http.GET();
    http.end();
    Serial.print("Blynk HTTP="); Serial.println(code);
    return code > 0 && code < 400;
}

bool BlynkClient::updateEstado(SystemState state) {
    if (!hasCredentials() || WiFi.status() != WL_CONNECTED) return false;

    esp_task_wdt_reset();

    String url = String("https://blynk.cloud/external/api/update?token=") + _token
        + "&V1=" + String(stateCode(state))
        + "&V2=" + stateText(state);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(4);
    HTTPClient http;
    http.setTimeout(4000);
    if (!http.begin(client, url)) return false;
    int code = http.GET();
    http.end();
    return code > 0 && code < 400;
}
