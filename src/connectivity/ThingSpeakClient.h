#pragma once
#include <Arduino.h>
#include "config/Config.h"

class ThingSpeakClient {
public:
    void configure(const char* apiKey, const char* channel);
    bool hasCredentials() const;
    bool send(float dist_cm, SystemState state);

private:
    char          _apiKey[32]   = "";
    char          _channel[16]  = "";
    unsigned long _lastSendMs   = 0;
    static constexpr uint32_t RATE_LIMIT_MS = 15000UL;
};
