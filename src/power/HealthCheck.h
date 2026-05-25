#pragma once
#include "config/Config.h"

enum HealthResult {
    HEALTH_OK,
    HEALTH_MONITORAR,
    HEALTH_BOIA_FALHA,
    HEALTH_SENSOR_FALHA,
};

namespace HealthCheck {
    HealthResult run(const PersistedConfig& cfg, float& distOut);
}
