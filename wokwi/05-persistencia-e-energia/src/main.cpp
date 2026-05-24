#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>

static constexpr uint32_t SERIAL_BAUD_RATE = 115200;

static constexpr uint8_t TRIG_PIN = 4;
static constexpr uint8_t ECHO_PIN = 5;
static constexpr uint8_t FLOAT_PIN = 13;

static constexpr uint8_t LED_GREEN = 16;
static constexpr uint8_t LED_YELLOW = 17;
static constexpr uint8_t LED_RED = 18;
static constexpr uint8_t LED_BLUE = 19;

static constexpr char PREFS_NAMESPACE[] = "flood-cfg";
static constexpr uint8_t PREFS_SCHEMA_VERSION = 1;

struct PersistedConfig {
  uint32_t bootCount = 0;
  uint32_t healthCount = 0;
  float warnCm = 50.0f;
  float critCm = 30.0f;
  float hystCm = 3.0f;
  uint32_t debounceMs = 200;
  uint32_t healthIntervalSec = 15;
  uint32_t sleepIntervalSec = 10;
};

Preferences prefs;
PersistedConfig config;

volatile bool floatEdgePending = false;
volatile unsigned long floatEdgeMs = 0;

bool monitoringMode = false;
unsigned long lastBlueToggleMs = 0;
unsigned long lastSampleMs = 0;

enum State {
  NORMAL,
  ATENCAO,
  RISCO,
};

const char* stateName(State state) {
  switch (state) {
    case NORMAL: return "NORMAL";
    case ATENCAO: return "ATENCAO";
    case RISCO: return "RISCO";
  }

  return "?";
}

State classifyState(float distanceCm, bool floatActive) {
  if (floatActive) {
    if (distanceCm >= 0.0f && distanceCm < 30.0f) {
      return RISCO;
    }

    return ATENCAO;
  }

  if (distanceCm >= 0.0f && distanceCm < 30.0f) {
    return RISCO;
  }

  if (distanceCm >= 0.0f && distanceCm < 80.0f) {
    return ATENCAO;
  }

  return NORMAL;
}

void updateActuators(State state) {
  digitalWrite(LED_GREEN, state == NORMAL ? HIGH : LOW);
  digitalWrite(LED_YELLOW, state == ATENCAO ? HIGH : LOW);
  digitalWrite(LED_RED, state == RISCO ? HIGH : LOW);
}

void IRAM_ATTR onFloatChange() {
  floatEdgePending = true;
  floatEdgeMs = millis();
}

void setIndicators(bool green, bool yellow, bool red, bool blue) {
  digitalWrite(LED_GREEN, green ? HIGH : LOW);
  digitalWrite(LED_YELLOW, yellow ? HIGH : LOW);
  digitalWrite(LED_RED, red ? HIGH : LOW);
  digitalWrite(LED_BLUE, blue ? HIGH : LOW);
}

void printConfig() {
  Serial.print("bootCount=");
  Serial.print(config.bootCount);
  Serial.print(" | healthCount=");
  Serial.print(config.healthCount);
  Serial.print(" | T_WARN=");
  Serial.print(config.warnCm, 1);
  Serial.print(" | T_CRIT=");
  Serial.print(config.critCm, 1);
  Serial.print(" | HYST=");
  Serial.print(config.hystCm, 1);
  Serial.print(" | DEBOUNCE_MS=");
  Serial.print(config.debounceMs);
  Serial.print(" | HC_INTERVAL=");
  Serial.print(config.healthIntervalSec);
  Serial.print("s | SLEEP_INTERVAL=");
  Serial.print(config.sleepIntervalSec);
  Serial.println("s");
}

void loadConfigFromNvs() {
  if (prefs.getUChar("schema", 0) != PREFS_SCHEMA_VERSION) {
    prefs.putUChar("schema", PREFS_SCHEMA_VERSION);
    prefs.putULong("bootCount", 0);
    prefs.putULong("healthCount", 0);
    prefs.putFloat("T_WARN", config.warnCm);
    prefs.putFloat("T_CRIT", config.critCm);
    prefs.putFloat("HYST", config.hystCm);
    prefs.putULong("DEBOUNCE_MS", config.debounceMs);
    prefs.putULong("HC_INTERVAL", config.healthIntervalSec);
    prefs.putULong("SLEEP_INTERVAL", config.sleepIntervalSec);
  }

  config.bootCount = prefs.getULong("bootCount", 0);
  config.healthCount = prefs.getULong("healthCount", 0);
  config.warnCm = prefs.getFloat("T_WARN", config.warnCm);
  config.critCm = prefs.getFloat("T_CRIT", config.critCm);
  config.hystCm = prefs.getFloat("HYST", config.hystCm);
  config.debounceMs = prefs.getULong("DEBOUNCE_MS", config.debounceMs);
  config.healthIntervalSec = prefs.getULong("HC_INTERVAL", config.healthIntervalSec);
  config.sleepIntervalSec = prefs.getULong("SLEEP_INTERVAL", config.sleepIntervalSec);
}

void saveCounters() {
  prefs.putULong("bootCount", config.bootCount);
  prefs.putULong("healthCount", config.healthCount);
}

float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  const unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000UL);
  if (duration == 0) {
    return -1.0f;
  }

  return duration / 58.0f;
}

bool debounceFloatLow(uint32_t debounceMs) {
  const unsigned long start = millis();
  while (millis() - start < debounceMs) {
    esp_task_wdt_reset();
    if (digitalRead(FLOAT_PIN) == HIGH) {
      return false;
    }
    delay(10);
  }

  return digitalRead(FLOAT_PIN) == LOW;
}

void enterDeepSleep(const char* reason, uint32_t wakeSeconds) {
  setIndicators(false, false, false, false);
  Serial.print("deep sleep: ");
  Serial.print(reason);
  Serial.print(" | wake em ");
  Serial.print(wakeSeconds);
  Serial.println("s");
  delay(50);

  esp_sleep_enable_ext0_wakeup(GPIO_NUM_13, 0);
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(wakeSeconds) * 1000000ULL);
  Serial.flush();
  esp_deep_sleep_start();
}

bool runHealthCheck() {
  config.healthCount++;
  saveCounters();

  esp_task_wdt_reset();

  const float distance = readDistanceCm();
  const bool sensorOk = distance > 0.0f && distance < 400.0f;

  if (sensorOk) {
    Serial.print("health check OK | dist_cm=");
    Serial.println(distance, 1);
    setIndicators(true, false, false, false);
    delay(150);
    setIndicators(false, false, false, false);
    return true;
  }

  Serial.println("health check FALHOU | sem eco valido");
  setIndicators(false, false, true, false);
  delay(250);
  setIndicators(false, false, false, false);
  return false;
}

void startMonitoringMode() {
  monitoringMode = true;
  lastBlueToggleMs = millis();
  lastSampleMs = 0;
  setIndicators(true, false, false, true);
  Serial.println("boia ativa confirmada | monitoramento ligado");
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(300);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(FLOAT_PIN, INPUT_PULLUP);

  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_BLUE, OUTPUT);

  digitalWrite(TRIG_PIN, LOW);
  setIndicators(false, false, false, false);

  prefs.begin(PREFS_NAMESPACE, false);
  loadConfigFromNvs();

  config.bootCount++;
  saveCounters();

  esp_task_wdt_add(NULL);
  attachInterrupt(digitalPinToInterrupt(FLOAT_PIN), onFloatChange, CHANGE);

  Serial.println("05-persistencia-e-energia: NVS + debounce + health check + deep sleep");
  printConfig();

  const esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
  Serial.print("wakeCause=");
  Serial.println(static_cast<int>(wakeCause));

  if (wakeCause == ESP_SLEEP_WAKEUP_TIMER) {
    runHealthCheck();
    enterDeepSleep("health check concluido", config.healthIntervalSec);
  }

  if (digitalRead(FLOAT_PIN) == LOW && debounceFloatLow(config.debounceMs)) {
    startMonitoringMode();
    return;
  }

  enterDeepSleep("idle sem boia", config.sleepIntervalSec);
}

void loop() {
  esp_task_wdt_reset();

  if (!monitoringMode) {
    delay(50);
    return;
  }

  if (millis() - lastBlueToggleMs >= 250) {
    digitalWrite(LED_BLUE, !digitalRead(LED_BLUE));
    lastBlueToggleMs = millis();
  }

  if (millis() - lastSampleMs >= 1000) {
    const float distance = readDistanceCm();
    const bool floatActive = digitalRead(FLOAT_PIN) == LOW;
    const State state = classifyState(distance, floatActive);

    updateActuators(state);

    Serial.print("monitorando | dist_cm=");
    if (distance < 0.0f) {
      Serial.print("sem_leitura");
    } else {
      Serial.print(distance, 1);
    }
    Serial.print(" | boia=");
    Serial.print(floatActive ? "ativa" : "inativa");
    Serial.print(" | estado=");
    Serial.println(stateName(state));
    lastSampleMs = millis();
  }

  if (floatEdgePending && millis() - floatEdgeMs >= config.debounceMs) {
    floatEdgePending = false;

    const bool floatActive = digitalRead(FLOAT_PIN) == LOW;
    if (!floatActive) {
      Serial.println("boia liberada apos debounce | voltando ao deep sleep");
      enterDeepSleep("boia desativada", config.sleepIntervalSec);
    } else {
      Serial.println("boia ainda ativa apos debounce");
    }
  }

  delay(20);
}