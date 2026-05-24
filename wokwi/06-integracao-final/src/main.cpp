#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

static const char* WIFI_SSID = "Wokwi-GUEST";
static const char* WIFI_PASS = "";

static const char* TG_TOKEN = "8657303696:AAEH8z1SHdXRUjoR1eG9J7AQDrFbAZKLLTM";
static const char* TG_CHAT_ID = "7021276298";

#define BLYNK_TEMPLATE_ID "TMPL2BF-VedMX"
#define BLYNK_TEMPLATE_NAME "Monitoramento do Alerta Alagamento"
#define BLYNK_AUTH_TOKEN "qocCMWII4rxHW_4LHnmdUPr1fG8esWKH"

static const char* BLYNK_TOKEN = BLYNK_AUTH_TOKEN;

static const char* TS_API_KEY = "RW9K1SV7OCHCG6CO";
static const char* TS_CHANNEL = "3392176";

static constexpr uint32_t SERIAL_BAUD_RATE = 115200;

static constexpr uint8_t TRIG_PIN = 4;
static constexpr uint8_t ECHO_PIN = 5;
static constexpr uint8_t FLOAT_PIN = 13;

static constexpr uint8_t LED_GREEN = 16;
static constexpr uint8_t LED_YELLOW = 17;
static constexpr uint8_t LED_RED = 18;
static constexpr uint8_t LED_BLUE = 19;
static constexpr uint8_t RELAY_PIN = 21;
static constexpr uint8_t SIREN_LED_PIN = 22;

static constexpr char PREFS_NAMESPACE[] = "flood-cfg";
static constexpr uint8_t PREFS_SCHEMA_VERSION = 2;
static constexpr size_t ALERT_QUEUE_MAX_SIZE = 20;

static constexpr uint32_t WIFI_RETRY_DELAY_MS = 5000UL;
static constexpr uint8_t WIFI_RETRY_COUNT = 3;

enum State {
  STANDBY,
  NORMAL,
  ATENCAO,
  RISCO,
};

enum SystemMode {
  SLEEPING,
  MONITORING,
};

enum NotificationKind {
  ALERT_KIND,
  RECOVERY_KIND,
  SYSTEM_FAULT_KIND,
};

struct PersistedConfig {
  uint32_t bootCount = 0;
  uint32_t healthCount = 0;
  float warnCm = 50.0f;
  float critCm = 30.0f;
  float hystCm = 3.0f;
  uint32_t debounceMs = 200;
  uint32_t healthIntervalSec = 15;
  uint32_t alertCooldownSec = 60;
  uint32_t sleepIntervalSec = 10;
};

struct PendingNotification {
  NotificationKind kind;
  State state;
  float distCm;
  unsigned long tsMs;
};

class AlertQueue {
 public:
  void push(const PendingNotification& item) {
    if (count_ == ALERT_QUEUE_MAX_SIZE) {
      head_ = (head_ + 1) % ALERT_QUEUE_MAX_SIZE;
      --count_;
    }

    items_[tail_] = item;
    tail_ = (tail_ + 1) % ALERT_QUEUE_MAX_SIZE;
    ++count_;
  }

  bool pop(PendingNotification& item) {
    if (count_ == 0) {
      return false;
    }

    item = items_[head_];
    head_ = (head_ + 1) % ALERT_QUEUE_MAX_SIZE;
    --count_;
    return true;
  }

  bool empty() const {
    return count_ == 0;
  }

  size_t count() const {
    return count_;
  }

 private:
  PendingNotification items_[ALERT_QUEUE_MAX_SIZE]{};
  size_t head_ = 0;
  size_t tail_ = 0;
  size_t count_ = 0;
};

Preferences prefs;
PersistedConfig config;
AlertQueue alertQueue;

SystemMode systemMode = SLEEPING;
State currentState = STANDBY;

bool wifiOk = false;
bool floatEdgePending = false;
unsigned long floatEdgeMs = 0;
bool blueOn = false;

float lastDistanceCm = -1.0f;
bool lastFloatActive = false;

unsigned long lastBlueToggleMs = 0;
unsigned long lastSampleMs = 0;
unsigned long lastHealthCheckMs = 0;
unsigned long lastDashboardMs = 0;
unsigned long lastWifiRetryMs = 0;
unsigned long lastTelegramAlertMs = 0;
unsigned long sleepUntilMs = 0;

void IRAM_ATTR onFloatChange() {
  floatEdgePending = true;
  floatEdgeMs = millis();
}

bool hasValue(const char* value) {
  return value != nullptr && value[0] != '\0';
}

const char* stateName(State state) {
  switch (state) {
    case STANDBY: return "STANDBY";
    case NORMAL: return "NORMAL";
    case ATENCAO: return "ATENCAO";
    case RISCO: return "RISCO";
  }

  return "?";
}

int stateCode(State state) {
  switch (state) {
    case STANDBY: return 0;
    case NORMAL: return 1;
    case ATENCAO: return 2;
    case RISCO: return 3;
  }

  return -1;
}

void printHttpResult(const char* label, int code) {
  Serial.print(label);
  Serial.print(" HTTP=");
  Serial.println(code);
}

void applyStateOutputs(State state) {
  digitalWrite(LED_GREEN, state == NORMAL ? HIGH : LOW);
  digitalWrite(LED_YELLOW, state == ATENCAO ? HIGH : LOW);
  digitalWrite(LED_RED, state == RISCO ? HIGH : LOW);
  digitalWrite(RELAY_PIN, state == RISCO ? HIGH : LOW);
  digitalWrite(SIREN_LED_PIN, state == RISCO ? HIGH : LOW);
}

void setBlueIndicator(bool on) {
  blueOn = on;
  digitalWrite(LED_BLUE, on ? HIGH : LOW);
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
    prefs.putULong("ALERT_CD", config.alertCooldownSec);
    prefs.putULong("SLEEP_INTERVAL", config.sleepIntervalSec);
  }

  config.bootCount = prefs.getULong("bootCount", 0);
  config.healthCount = prefs.getULong("healthCount", 0);
  config.warnCm = prefs.getFloat("T_WARN", config.warnCm);
  config.critCm = prefs.getFloat("T_CRIT", config.critCm);
  config.hystCm = prefs.getFloat("HYST", config.hystCm);
  config.debounceMs = prefs.getULong("DEBOUNCE_MS", config.debounceMs);
  config.healthIntervalSec = prefs.getULong("HC_INTERVAL", config.healthIntervalSec);
  config.alertCooldownSec = prefs.getULong("ALERT_CD", config.alertCooldownSec);
  config.sleepIntervalSec = prefs.getULong("SLEEP_INTERVAL", config.sleepIntervalSec);
}

void saveCounters() {
  prefs.putULong("bootCount", config.bootCount);
  prefs.putULong("healthCount", config.healthCount);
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
  Serial.print("s | ALERT_CD=");
  Serial.print(config.alertCooldownSec);
  Serial.print("s | SLEEP_INTERVAL=");
  Serial.print(config.sleepIntervalSec);
  Serial.println("s");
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

bool floatIsActive() {
  return digitalRead(FLOAT_PIN) == LOW;
}

bool debounceFloatState(bool expectedActive, uint32_t debounceMs) {
  const unsigned long start = millis();

  while (millis() - start < debounceMs) {
    if (floatIsActive() != expectedActive) {
      return false;
    }
    delay(10);
  }

  return floatIsActive() == expectedActive;
}

bool connectWifi(uint8_t retryCount = WIFI_RETRY_COUNT) {
  if (!hasValue(WIFI_SSID)) {
    Serial.println("WiFi pulado: WIFI_SSID vazio");
    wifiOk = false;
    return false;
  }

  Serial.print("WiFi conectando em ");
  Serial.println(WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  for (uint8_t attempt = 1; attempt <= retryCount; ++attempt) {
    const unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_RETRY_DELAY_MS) {
      delay(250);
    }

    if (WiFi.status() == WL_CONNECTED) {
      wifiOk = true;
      Serial.print("WiFi OK, IP=");
      Serial.println(WiFi.localIP());
      return true;
    }

    Serial.print("WiFi tentativa ");
    Serial.print(attempt);
    Serial.println(" falhou");

    if (attempt < retryCount) {
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }

  wifiOk = false;
  Serial.println("WiFi indisponivel - operando em modo local");
  return false;
}

String formatDistance(float distanceCm) {
  if (distanceCm < 0.0f) {
    return "sem_leitura";
  }

  return String(distanceCm, 1) + "cm";
}

String buildNotificationText(const PendingNotification& notification) {
  String text;

  switch (notification.kind) {
    case ALERT_KIND:
      text = stateName(notification.state);
      break;
    case RECOVERY_KIND:
      text = "NORMALIZADO";
      break;
    case SYSTEM_FAULT_KIND:
      text = "FALHA SISTEMA";
      break;
  }

  text += " | dist=";
  text += formatDistance(notification.distCm);
  text += " | t=";
  text += String(notification.tsMs / 1000UL);
  text += "s";
  return text;
}

bool sendTelegramMessage(const String& text) {
  if (!hasValue(TG_TOKEN) || !hasValue(TG_CHAT_ID)) {
    Serial.println("Telegram pulado: TG_TOKEN ou TG_CHAT_ID vazio");
    return false;
  }

  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  const String url = String("https://api.telegram.org/bot") + TG_TOKEN + "/sendMessage";

  if (!http.begin(client, url)) {
    Serial.println("Telegram begin falhou");
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  const String body = String("{\"chat_id\":\"") + TG_CHAT_ID + "\",\"text\":\"" + text + "\"}";
  const int code = http.POST(body);
  printHttpResult("Telegram", code);
  http.end();
  return code > 0 && code < 400;
}

bool sendBlynkUpdate(State state, float distanceCm, bool floatActive) {
  if (!hasValue(BLYNK_TOKEN)) {
    Serial.println("Blynk pulado: BLYNK_TOKEN vazio");
    return false;
  }

  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  const String url = String("https://blynk.cloud/external/api/update?token=") + BLYNK_TOKEN +
                     "&V0=" + String(distanceCm < 0.0f ? -1.0f : distanceCm, 1) +
                     "&V1=" + String(stateCode(state)) +
                     "&V2=" + String(floatActive ? 1 : 0);

  if (!http.begin(client, url)) {
    Serial.println("Blynk begin falhou");
    return false;
  }

  const int code = http.GET();
  printHttpResult("Blynk", code);
  http.end();
  return code > 0 && code < 400;
}

bool sendThingSpeakUpdate(State state, float distanceCm, bool floatActive) {
  if (!hasValue(TS_API_KEY)) {
    Serial.println("ThingSpeak pulado: TS_API_KEY vazio");
    return false;
  }

  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  const String url = String("https://api.thingspeak.com/update?api_key=") + TS_API_KEY +
                     "&field1=" + String(distanceCm < 0.0f ? -1.0f : distanceCm, 1) +
                     "&field2=" + String(stateCode(state)) +
                     "&field3=" + String(floatActive ? 1 : 0);

  if (!http.begin(client, url)) {
    Serial.println("ThingSpeak begin falhou");
    return false;
  }

  const int code = http.GET();
  printHttpResult("ThingSpeak", code);
  http.end();
  return code > 0 && code < 400;
}

void queueOrSendNotification(NotificationKind kind, State state, float distanceCm) {
  const PendingNotification notification{kind, state, distanceCm, millis()};

  if (wifiOk && WiFi.status() == WL_CONNECTED && sendTelegramMessage(buildNotificationText(notification))) {
    if (kind == ALERT_KIND) {
      lastTelegramAlertMs = millis();
    }
    return;
  }

  if (!hasValue(TG_TOKEN) || !hasValue(TG_CHAT_ID)) {
    return;
  }

  alertQueue.push(notification);
  Serial.print("Telegram enfileirado | fila=");
  Serial.println(alertQueue.count());

  if (kind == ALERT_KIND) {
    lastTelegramAlertMs = millis();
  }
}

void drainAlertQueue() {
  if (!wifiOk || WiFi.status() != WL_CONNECTED) {
    return;
  }

  PendingNotification notification;
  while (!alertQueue.empty()) {
    if (!alertQueue.pop(notification)) {
      break;
    }

    if (!sendTelegramMessage(buildNotificationText(notification))) {
      alertQueue.push(notification);
      break;
    }

    if (notification.kind == ALERT_KIND) {
      lastTelegramAlertMs = millis();
    }

    delay(1000);
  }
}

void publishDashboards(State state, float distanceCm, bool floatActive) {
  if (!wifiOk || WiFi.status() != WL_CONNECTED) {
    return;
  }

  sendBlynkUpdate(state, distanceCm, floatActive);
  sendThingSpeakUpdate(state, distanceCm, floatActive);
}

State classifyState(State current, float distanceCm, bool floatActive) {
  if (distanceCm < 0.0f) {
    return current;
  }

  if (floatActive) {
    if (distanceCm < config.critCm) {
      return RISCO;
    }

    return ATENCAO;
  }

  switch (current) {
    case RISCO:
      if (distanceCm > config.critCm + config.hystCm) {
        return ATENCAO;
      }
      return RISCO;
    case ATENCAO:
      if (distanceCm > config.warnCm + config.hystCm) {
        return NORMAL;
      }
      if (distanceCm < config.critCm) {
        return RISCO;
      }
      return ATENCAO;
    case NORMAL:
    case STANDBY:
    default:
      if (distanceCm < config.critCm) {
        return RISCO;
      }
      if (distanceCm < config.warnCm) {
        return ATENCAO;
      }
      return NORMAL;
  }
}

void printSampleLine(float distanceCm, bool floatActive, State state) {
  Serial.print("dist_cm=");
  if (distanceCm < 0.0f) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distanceCm, 1);
  }

  Serial.print(" | boia=");
  Serial.print(floatActive ? "ativa" : "inativa");
  Serial.print(" | estado=");
  Serial.println(stateName(state));
}

void enterStandbyMode(const char* reason, bool notifyRecovery) {
  if (notifyRecovery) {
    queueOrSendNotification(RECOVERY_KIND, STANDBY, lastDistanceCm);
  }

  systemMode = SLEEPING;
  currentState = STANDBY;
  applyStateOutputs(STANDBY);
  setBlueIndicator(false);
  sleepUntilMs = millis() + static_cast<unsigned long>(config.sleepIntervalSec) * 1000UL;

  Serial.print("standby: ");
  Serial.print(reason);
  Serial.print(" | wake em ");
  Serial.print(config.sleepIntervalSec);
  Serial.println("s");

  publishDashboards(STANDBY, lastDistanceCm, false);
}

void startMonitoringMode(const char* reason) {
  systemMode = MONITORING;
  lastSampleMs = 0;
  lastDashboardMs = 0;
  lastHealthCheckMs = millis();
  lastBlueToggleMs = millis();
  setBlueIndicator(true);

  currentState = classifyState(STANDBY, lastDistanceCm, lastFloatActive);
  applyStateOutputs(currentState);

  Serial.print("monitorando: ");
  Serial.println(reason);

  publishDashboards(currentState, lastDistanceCm, lastFloatActive);

  if (currentState == ATENCAO || currentState == RISCO) {
    queueOrSendNotification(ALERT_KIND, currentState, lastDistanceCm);
  }
}

bool runHealthCheck(const char* origin) {
  config.healthCount++;
  saveCounters();

  const float distanceCm = readDistanceCm();
  const bool sensorOk = distanceCm > 0.0f;
  const bool floatActive = floatIsActive();

  Serial.print("health check (");
  Serial.print(origin);
  Serial.print(") | dist_cm=");
  if (distanceCm < 0.0f) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distanceCm, 1);
  }
  Serial.print(" | boia=");
  Serial.print(floatActive ? "ativa" : "inativa");
  Serial.print(" | wifi=");
  Serial.println(wifiOk ? "ok" : "offline");

  if (!sensorOk) {
    queueOrSendNotification(SYSTEM_FAULT_KIND, STANDBY, distanceCm);
    return false;
  }

  if (!wifiOk) {
    lastWifiRetryMs = millis();
    if (connectWifi()) {
      drainAlertQueue();
    }
  }

  if (wifiOk && WiFi.status() == WL_CONNECTED) {
    publishDashboards(currentState, distanceCm, floatActive);
  }

  return true;
}

void handleStateTransition(State previous, State next, float distanceCm, bool floatActive) {
  if (previous == next) {
    return;
  }

  Serial.print("Transicao ");
  Serial.print(stateName(previous));
  Serial.print(" -> ");
  Serial.println(stateName(next));

  applyStateOutputs(next);
  publishDashboards(next, distanceCm, floatActive);

  if (next == NORMAL && previous != STANDBY) {
    queueOrSendNotification(RECOVERY_KIND, next, distanceCm);
    lastTelegramAlertMs = 0;
    return;
  }

  if (next == ATENCAO) {
    if (!floatActive && distanceCm >= 0.0f && distanceCm < config.warnCm) {
      Serial.println("Anomalia: sensor indica ATENCAO sem boia ativa; verificar boia/acionamento.");
    }

    queueOrSendNotification(ALERT_KIND, next, distanceCm);
    return;
  }

  if (next == RISCO) {
    lastTelegramAlertMs = 0;
    queueOrSendNotification(ALERT_KIND, next, distanceCm);
    return;
  }
}

void maintainBlueIndicator() {
  const unsigned long blinkInterval = systemMode == MONITORING ? 250UL : 1000UL;
  if (millis() - lastBlueToggleMs >= blinkInterval) {
    blueOn = !blueOn;
    digitalWrite(LED_BLUE, blueOn ? HIGH : LOW);
    lastBlueToggleMs = millis();
  }
}

void sampleMonitoringLoop() {
  if (millis() - lastSampleMs < 1000UL) {
    return;
  }

  lastDistanceCm = readDistanceCm();
  lastFloatActive = floatIsActive();

  const State nextState = classifyState(currentState, lastDistanceCm, lastFloatActive);
  handleStateTransition(currentState, nextState, lastDistanceCm, lastFloatActive);
  currentState = nextState;

  printSampleLine(lastDistanceCm, lastFloatActive, currentState);
  lastSampleMs = millis();

  if (currentState == ATENCAO || currentState == RISCO) {
    const unsigned long cooldownMs = static_cast<unsigned long>(config.alertCooldownSec) * 1000UL;
    if (lastTelegramAlertMs == 0 || millis() - lastTelegramAlertMs >= cooldownMs) {
      queueOrSendNotification(ALERT_KIND, currentState, lastDistanceCm);
    }
  }

  if (millis() - lastDashboardMs >= 15000UL) {
    publishDashboards(currentState, lastDistanceCm, lastFloatActive);
    lastDashboardMs = millis();
  }
}

void handleFloatEdge() {
  if (!floatEdgePending) {
    return;
  }

  if (millis() - floatEdgeMs < config.debounceMs) {
    return;
  }

  floatEdgePending = false;

  if (systemMode == SLEEPING && floatIsActive() && debounceFloatState(true, config.debounceMs)) {
    lastDistanceCm = readDistanceCm();
    lastFloatActive = true;
    startMonitoringMode("boia ativa confirmada");
    return;
  }

  if (systemMode == MONITORING && !floatIsActive() && debounceFloatState(false, config.debounceMs)) {
    enterStandbyMode("boia desativada", true);
    return;
  }

  if (systemMode == MONITORING && floatIsActive()) {
    Serial.println("boia ainda ativa apos debounce");
  }
}

void maybeReconnectWifi() {
  if (wifiOk && WiFi.status() == WL_CONNECTED) {
    return;
  }

  if (millis() - lastWifiRetryMs < 30000UL) {
    return;
  }

  lastWifiRetryMs = millis();
  connectWifi();

  if (wifiOk) {
    drainAlertQueue();
    publishDashboards(currentState, lastDistanceCm, lastFloatActive);
  }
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
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(SIREN_LED_PIN, OUTPUT);

  digitalWrite(TRIG_PIN, LOW);
  applyStateOutputs(STANDBY);
  setBlueIndicator(false);

  prefs.begin(PREFS_NAMESPACE, false);
  loadConfigFromNvs();

  config.bootCount++;
  saveCounters();

  Serial.println("06-integracao-final: sensores + estados + atuadores + conectividade + persistencia");
  printConfig();

  wifiOk = connectWifi();

  attachInterrupt(digitalPinToInterrupt(FLOAT_PIN), onFloatChange, CHANGE);

  lastDistanceCm = readDistanceCm();
  lastFloatActive = floatIsActive();
  lastHealthCheckMs = millis();
  lastDashboardMs = millis();
  lastWifiRetryMs = millis();

  if (lastFloatActive) {
    startMonitoringMode("boot com boia ativa");
  } else {
    enterStandbyMode("boot sem boia", false);
  }
}

void loop() {
  maintainBlueIndicator();
  maybeReconnectWifi();

  if (millis() - lastHealthCheckMs >= static_cast<unsigned long>(config.healthIntervalSec) * 1000UL) {
    runHealthCheck(systemMode == MONITORING ? "monitoramento" : "standby");
    lastHealthCheckMs = millis();

    if (systemMode == SLEEPING && floatIsActive()) {
      lastDistanceCm = readDistanceCm();
      lastFloatActive = true;
      startMonitoringMode("health check detectou boia ativa");
    }
  }

  handleFloatEdge();

  if (systemMode == SLEEPING) {
    if (millis() >= sleepUntilMs) {
      runHealthCheck("timer");
      sleepUntilMs = millis() + static_cast<unsigned long>(config.sleepIntervalSec) * 1000UL;
    }

    delay(50);
    return;
  }

  sampleMonitoringLoop();

  delay(20);
}