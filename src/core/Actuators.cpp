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
}

void setEstado(SystemState state) {
    digitalWrite(GPIO_LED_VRD, state == NORMAL  ? HIGH : LOW);
    digitalWrite(GPIO_LED_AML, state == ATENCAO ? HIGH : LOW);
    digitalWrite(GPIO_LED_VRM, state == RISCO   ? HIGH : LOW);  // aciona LED + rele juntos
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
