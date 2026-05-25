#include "power/SleepManager.h"
#include "config/Config.h"
#include "core/Actuators.h"

namespace SleepManager {

void enterDeepSleep(uint32_t timerSec) {
    Actuators::apagaTudo();

    Serial.print("deep sleep | ext0=GPIO"); Serial.print(GPIO_BOIA);
    Serial.print(" LOW | timer="); Serial.print(timerSec); Serial.println("s");
    Serial.flush();
    delay(50);

    esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(GPIO_BOIA), 0);
    esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(timerSec) * 1000000ULL);
    esp_deep_sleep_start();
}

esp_sleep_wakeup_cause_t getWakeupCause() {
    return esp_sleep_get_wakeup_cause();
}

} // namespace SleepManager
