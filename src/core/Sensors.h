#pragma once
#include "config/Config.h"

namespace Sensors {
    void  init();
    float medirDistanciaFiltrada(uint8_t n, uint8_t minValidas);
    bool  boiaAtiva();
    int   getFalhasConsecutivas();
    void  resetFalhas();
}
