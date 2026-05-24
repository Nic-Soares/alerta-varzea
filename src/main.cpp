#include <Arduino.h>

#include "config/Config.h"
#include "core/Sensors.h"

static constexpr uint8_t LED_GREEN_PIN = 14;
static constexpr uint8_t LED_YELLOW_PIN = 12;
static constexpr uint8_t LED_RED_PIN = 13;
static constexpr float ATENCAO_CM = 19.0f;
static constexpr float RISCO_CM = 7.0f;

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
  if (distanceCm < RISCO_CM) {
    return "RISCO";
  }
  if (distanceCm < ATENCAO_CM) {
    return "ATENCAO";
  }
  return "NORMAL";
}

void initActuators() {
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_YELLOW_PIN, OUTPUT);
  pinMode(LED_RED_PIN, OUTPUT);

  digitalWrite(LED_GREEN_PIN, LOW);
  digitalWrite(LED_YELLOW_PIN, LOW);
  digitalWrite(LED_RED_PIN, LOW);
}

void runLedSelfTest() {
  Serial.println("self-test: acendendo LEDs por 350ms cada");

  digitalWrite(LED_GREEN_PIN, HIGH);
  delay(350);
  digitalWrite(LED_GREEN_PIN, LOW);

  digitalWrite(LED_YELLOW_PIN, HIGH);
  delay(350);
  digitalWrite(LED_YELLOW_PIN, LOW);

  digitalWrite(LED_RED_PIN, HIGH);
  delay(350);
  digitalWrite(LED_RED_PIN, LOW);
}

void updateActuators(State state) {
  digitalWrite(LED_GREEN_PIN, state == NORMAL ? HIGH : LOW);
  digitalWrite(LED_YELLOW_PIN, state == ATENCAO ? HIGH : LOW);
  digitalWrite(LED_RED_PIN, state == RISCO ? HIGH : LOW);
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  initSensors();
  initActuators();
  runLedSelfTest();

  Serial.println("fisico-02: maquina de estados (NORMAL, ATENCAO, RISCO)");
  Serial.println("pinos: trig=22 echo=23 boia=input=33 leds=14/12/13");
  Serial.println("colunas: estado_maquina=decisao do sistema | faixa_sensor=leitura bruta | boia=entrada de alerta");
}

void loop() {
  static State current = NORMAL;

  const SensorReading reading = readSensors();
  const float distanceCm = reading.distanceCm;
  const bool floatActive = reading.floatActive;
  const char* distanceClass = classifyDistance(distanceCm);

  State next = current;

  if (reading.hasDistance && distanceCm < RISCO_CM) {
    next = RISCO;
  } else if (floatActive) {
    next = ATENCAO;
  } else if (reading.hasDistance && distanceCm < ATENCAO_CM) {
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

  if (!floatActive && reading.hasDistance && distanceCm >= RISCO_CM && distanceCm < ATENCAO_CM) {
    Serial.println("Anomalia: sensor indica ATENCAO sem boia ativa; boia pode ter falhado.");
  }

  updateActuators(current);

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
  Serial.print(" | saidas(G/Y/R/S)=");
  Serial.print(digitalRead(LED_GREEN_PIN));
  Serial.print('/');
  Serial.print(digitalRead(LED_YELLOW_PIN));
  Serial.print('/');
  Serial.print(digitalRead(LED_RED_PIN));
  Serial.println();

  delay(SENSOR_SAMPLE_INTERVAL_MS);
}
