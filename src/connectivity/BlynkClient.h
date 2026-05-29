#pragma once
#include <Arduino.h>
#include "config/Config.h"

class BlynkClient {
public:
    void configure(const char* token);
    bool hasCredentials() const;

    // Grupo dados: V0 + V4
    bool updateData(float dist_cm, float distMax, float taxa, float projecaoMin);

    // Grupo status: V2 + V7 + V8 — só envia se valor mudou ou primeiro envio
    bool updateStatus(SystemState state, bool boiaOk, bool sensorOk);

private:
    char        _token[64]    = "";
    SystemState _lastState    = STANDBY;
    bool        _lastBoiaOk   = true;
    bool        _lastSensorOk = true;
    bool        _statusSynced = false;

    static String direcionamentoText(float taxa, float projecaoMin);
    static int    riscoValue(SystemState s);
};
