#include <Arduino.h>
#include "config/Config.h"

namespace {

float medirDistanciaCm() {
    digitalWrite(GPIO_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(GPIO_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(GPIO_TRIG, LOW);

    unsigned long duracaoUs = pulseIn(GPIO_ECHO, HIGH, ECHO_TIMEOUT_US);
    if (duracaoUs == 0) {
        return -1.0f;
    }

    return (duracaoUs * 0.0343f) / 2.0f;
}

void imprimirLeitura(float dist) {
    if (dist < 0.0f) {
        Serial.println("dist=INVALIDA timeout/no-echo");
        return;
    }

    Serial.print("dist=");
    Serial.print(dist, 2);
    Serial.println(" cm");
}

} // namespace

void setup() {
    Serial.begin(SERIAL_BAUD);
    delay(200);

    pinMode(GPIO_TRIG, OUTPUT);
    pinMode(GPIO_ECHO, INPUT);
    pinMode(GPIO_LED_VRD, OUTPUT);
    digitalWrite(GPIO_TRIG, LOW);
    digitalWrite(GPIO_LED_VRD, LOW);

    Serial.println();
    Serial.println("=== TESTE ULTRASSONICO ISOLADO ===");
    Serial.print("TRIG=");
    Serial.print(GPIO_TRIG);
    Serial.print(" ECHO=");
    Serial.print(GPIO_ECHO);
    Serial.print(" LED_VRD=");
    Serial.println(GPIO_LED_VRD);
    Serial.println("Lendo a cada 500ms...");
}

void loop() {
    const float dist = medirDistanciaCm();
    digitalWrite(GPIO_LED_VRD, dist >= 0.0f ? HIGH : LOW);
    imprimirLeitura(dist);
    delay(CYCLE_INTERVAL_MS);
}
