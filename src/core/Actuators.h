#pragma once
#include "config/Config.h"

namespace Actuators {
    void init();
    void setEstado(SystemState state);
    void setAzulFixo(bool on);
    void tickAzul(unsigned long intervalMs);
    bool getAzulState();
    void apagaTudo();
}
