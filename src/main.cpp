#include <Arduino.h>

#include "config/Config.h"
#include "core/Sensors.h"

static constexpr uint8_t LED_GREEN_PIN = 16;
static constexpr uint8_t LED_YELLOW_PIN = 17;
static constexpr uint8_t LED_RED_PIN = 18;
static constexpr uint8_t LED_BLUE_PIN = 19;
static constexpr uint8_t RELAY_PIN = 21;
static constexpr uint8_t LED_SIREN_PIN = 22;

enum State { NORMAL, ATENCAO, RISCO };

const char* stateName(State state) {
  switch (state) {
    case NORMAL:
      return "NORMAL";
    case ATENCAO:
      return "ATENCAO";
    case RISCO:
      return "RISCO";
  }
  return "?";
}

const char* classifyDistance(float distanceCm) {
  if (distanceCm < 0.0f) {
    return "SEM_LEITURA";
  }
  if (distanceCm < 30.0f) {
    return "RISCO";
  }
  if (distanceCm < 80.0f) {
    return "ATENCAO";
  }
  return "NORMAL";
}

void initActuators() {
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_YELLOW_PIN, OUTPUT);
  pinMode(LED_RED_PIN, OUTPUT);
  pinMode(LED_BLUE_PIN, OUTPUT);
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(LED_SIREN_PIN, OUTPUT);

  digitalWrite(LED_GREEN_PIN, LOW);
  digitalWrite(LED_YELLOW_PIN, LOW);
  digitalWrite(LED_RED_PIN, LOW);
  digitalWrite(LED_BLUE_PIN, LOW);
  digitalWrite(RELAY_PIN, LOW);
  digitalWrite(LED_SIREN_PIN, LOW);
}

void updateActuators(State state) {
  digitalWrite(LED_GREEN_PIN, state == NORMAL ? HIGH : LOW);
  digitalWrite(LED_YELLOW_PIN, state == ATENCAO ? HIGH : LOW);
  digitalWrite(LED_RED_PIN, state == RISCO ? HIGH : LOW);
  digitalWrite(RELAY_PIN, state == RISCO ? HIGH : LOW);
  digitalWrite(LED_SIREN_PIN, state == RISCO ? HIGH : LOW);
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  initSensors();
  initActuators();

  Serial.println("fisico-03: maquina de estados (NORMAL, ATENCAO, RISCO)");
  Serial.println("colunas: estado_maquina=decisao do sistema | faixa_sensor=leitura bruta | boia=gatilho primario");
}

void loop() {
  static State current = NORMAL;
  static unsigned long blueToggleMs = 0;

  const SensorReading reading = readSensors();
  const float distanceCm = reading.distanceCm;
  const bool floatActive = reading.floatActive;
  const char* distanceClass = classifyDistance(distanceCm);

  State next = current;

  if (floatActive) {
    next = (reading.hasDistance && distanceCm < 30.0f) ? RISCO : ATENCAO;
  } else if (reading.hasDistance && distanceCm < 30.0f) {
    next = RISCO;
  } else if (reading.hasDistance && distanceCm < 80.0f) {
    next = ATENCAO;
  } else {
    next = NORMAL;
  }

  if (next != current) {
    Serial.print("Transicao ");
    Serial.print(stateName(current));
    Serial.print(" -> ");
    Serial.println(stateName(next));
    current = next;
  }

  if (!floatActive && reading.hasDistance && distanceCm >= 30.0f && distanceCm < 80.0f) {
    Serial.println("Anomalia: sensor indica ATENCAO sem boia ativa; boia pode ter falhado.");
  }

  updateActuators(current);

  if (millis() - blueToggleMs >= 250UL) {
    digitalWrite(LED_BLUE_PIN, !digitalRead(LED_BLUE_PIN));
    blueToggleMs = millis();
  }

  Serial.print("estado_maquina=");
  Serial.print(stateName(current));
  Serial.print(" | distancia=");
  if (!reading.hasDistance) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distanceCm, 1);
  }
  Serial.print(" | faixa_sensor=");
  Serial.print(distanceClass);
  Serial.print(" | boia=");
  Serial.print(floatActive ? "ativa" : "inativa");
  Serial.print(" | saidas(G/Y/R/B/S)=");
  Serial.print(digitalRead(LED_GREEN_PIN));
  Serial.print('/');
  Serial.print(digitalRead(LED_YELLOW_PIN));
  Serial.print('/');
  Serial.print(digitalRead(LED_RED_PIN));
  Serial.print('/');
  Serial.print(digitalRead(LED_BLUE_PIN));
  Serial.print('/');
  Serial.println(digitalRead(LED_SIREN_PIN));

  delay(SENSOR_SAMPLE_INTERVAL_MS);
}
