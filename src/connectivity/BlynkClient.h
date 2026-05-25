#pragma once
#include <Arduino.h>
#include "config/Config.h"

class BlynkClient {
public:
    void configure(const char* token);
    bool hasCredentials() const;

    bool updateAll(SystemState state, float dist_cm, float taxa, float projecaoMin,
                   bool wifiOk, bool boiaOk, bool sensorOk);
    bool updateEstado(SystemState state);

private:
    char _token[64] = "";
    static String stateText(SystemState s);
    static int    stateCode(SystemState s);
};
