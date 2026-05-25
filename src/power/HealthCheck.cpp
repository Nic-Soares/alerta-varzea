#include "power/HealthCheck.h"
#include "core/Sensors.h"
#include <esp_task_wdt.h>

namespace HealthCheck {

HealthResult run(const PersistedConfig& cfg, float& distOut) {
    esp_task_wdt_reset();

    distOut = Sensors::medirDistanciaFiltrada(cfg.leiturasCiclo, cfg.leiturasMin);
    bool boia = Sensors::boiaAtiva();

    Serial.print("health | dist=");
    if (distOut < 0) Serial.print("sem_leitura");
    else             Serial.print(distOut, 1);
    Serial.print("cm | boia="); Serial.println(boia ? "ativa" : "inativa");

    if (distOut < 0.0f) return HEALTH_SENSOR_FALHA;

    if (distOut < cfg.tWarn && !boia) return HEALTH_BOIA_FALHA;
    if (distOut < cfg.tWarn &&  boia) return HEALTH_MONITORAR;

    return HEALTH_OK;
}

} // namespace HealthCheck
