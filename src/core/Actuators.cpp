#include "core/Actuators.h"

static unsigned long s_lastToggle = 0;
static bool          s_azulOn     = false;

namespace Actuators {

void init() {
    // GPIO_LED_AML (12) e strapping pin — LOW antes de qualquer outro pinMode
    pinMode(GPIO_LED_AML, OUTPUT);
    digitalWrite(GPIO_LED_AML, LOW);

    pinMode(GPIO_LED_VRD, OUTPUT);
    pinMode(GPIO_LED_VRM, OUTPUT);
    pinMode(GPIO_LED_AZL, OUTPUT);

    digitalWrite(GPIO_LED_VRD, LOW);
    digitalWrite(GPIO_LED_VRM, LOW);
    digitalWrite(GPIO_LED_AZL, LOW);
    s_azulOn = false;
    Serial.println("Actuators: init - VRD=LOW, AML=LOW, VRM=LOW, AZL=LOW");
}

void setEstado(SystemState state) {
    bool vrd = (state == NORMAL);
    bool aml = (state == ATENCAO);
    bool vrm = (state == RISCO);
    digitalWrite(GPIO_LED_VRD, vrd ? HIGH : LOW);
    digitalWrite(GPIO_LED_AML, aml ? HIGH : LOW);
    digitalWrite(GPIO_LED_VRM, vrm ? HIGH : LOW);  // aciona LED + rele juntos
    Serial.print("Actuators: setEstado -> ");
    switch(state) {
        case NORMAL:  Serial.print("NORMAL"); break;
        case ATENCAO: Serial.print("ATENCAO"); break;
        case RISCO:   Serial.print("RISCO"); break;
        default:      Serial.print("STANDBY"); break;
    }
    Serial.print(" | VRD="); Serial.print(vrd ? "HIGH" : "LOW");
    Serial.print(" AML="); Serial.print(aml ? "HIGH" : "LOW");
    Serial.print(" VRM="); Serial.println(vrm ? "HIGH" : "LOW");
}

void setAzulFixo(bool on) {
    s_azulOn = on;
    digitalWrite(GPIO_LED_AZL, on ? HIGH : LOW);
    s_lastToggle = millis();
}

void tickAzul(unsigned long intervalMs) {
    if (millis() - s_lastToggle >= intervalMs) {
        s_azulOn = !s_azulOn;
        digitalWrite(GPIO_LED_AZL, s_azulOn ? HIGH : LOW);
        s_lastToggle = millis();
    }
}

bool getAzulState() { return s_azulOn; }

void apagaTudo() {
    digitalWrite(GPIO_LED_VRD, LOW);
    digitalWrite(GPIO_LED_AML, LOW);
    digitalWrite(GPIO_LED_VRM, LOW);
    digitalWrite(GPIO_LED_AZL, LOW);
    s_azulOn = false;
}

} // namespace Actuators
