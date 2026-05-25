#include "core/Sensors.h"
#include <esp_task_wdt.h>

static int s_falhas = 0;

namespace Sensors {

void init() {
    pinMode(GPIO_TRIG, OUTPUT);
    pinMode(GPIO_ECHO, INPUT);
    pinMode(GPIO_BOIA, INPUT_PULLUP);
    digitalWrite(GPIO_TRIG, LOW);
}

static float medirUma() {
    digitalWrite(GPIO_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(GPIO_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(GPIO_TRIG, LOW);
    unsigned long dur = pulseIn(GPIO_ECHO, HIGH, ECHO_TIMEOUT_US);
    if (dur == 0) return -1.0f;
    float dist = (dur * 0.0343f) / 2.0f;
    return (dist >= BLIND_SPOT_CM) ? dist : -1.0f;
}

float medirDistanciaFiltrada(uint8_t n, uint8_t minValidas) {
    if (n > 10) n = 10;
    float leituras[10];
    uint8_t validas = 0;

    for (uint8_t i = 0; i < n; i++) {
        float d = medirUma();
        if (d > 0.0f) leituras[validas++] = d;
        if (i < n - 1) {
            delayMicroseconds(PULSE_GAP_US);
            esp_task_wdt_reset();
        }
    }

    if (validas < minValidas) {
        s_falhas++;
        return -1.0f;
    }

    for (uint8_t i = 0; i < validas - 1; i++)
        for (uint8_t j = i + 1; j < validas; j++)
            if (leituras[j] < leituras[i]) { float t = leituras[i]; leituras[i] = leituras[j]; leituras[j] = t; }

    s_falhas = 0;
    return leituras[validas / 2];
}

bool boiaAtiva() {
    return digitalRead(GPIO_BOIA) == LOW;
}

int  getFalhasConsecutivas() { return s_falhas; }
void resetFalhas()           { s_falhas = 0; }

} // namespace Sensors
