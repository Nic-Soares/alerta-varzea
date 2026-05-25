#pragma once
#include <Arduino.h>
#include <esp_sleep.h>

namespace SleepManager {
    void                     enterDeepSleep(uint32_t timerSec);
    esp_sleep_wakeup_cause_t getWakeupCause();
}
