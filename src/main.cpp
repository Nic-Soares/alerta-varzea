#include <Arduino.h>

#include "config/Config.h"
#include "core/Sensors.h"

enum State { NORMAL, ATENCAO, RISCO };

const char* stateName(State s) {
  switch (s) {
    case NORMAL: return "NORMAL";
    case ATENCAO: return "ATENCAO";
    case RISCO: return "RISCO";
  }
  return "?";
}

const char* classifyDistance(float distance) {
  if (distance < 0.0f) return "SEM_LEITURA";
  if (distance < 30.0f) return "RISCO";
  if (distance < 80.0f) return "ATENCAO";
  return "NORMAL";
}

bool isAttentionBand(float distance) {
  return distance >= 30.0f && distance < 80.0f;
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  initSensors();

  Serial.println("fisico-02: maquina de estados (NORMAL, ATENCAO, RISCO)");
  Serial.println("colunas: estado_maquina=decisao do sistema | faixa_sensor=leitura bruta | boia=gatilho primario");
}

void loop() {
  static State current = NORMAL;

  const SensorReading reading = readSensors();
  const float distance = reading.distanceCm;
  const bool floatActive = reading.floatActive;
  const char* distanceClass = classifyDistance(distance);

  State next = current;
  const bool sensorShowsAttention = reading.hasDistance && isAttentionBand(distance);

  // Regra: boia tem prioridade para iniciar ATENCAO
  if (floatActive) {
    next = (reading.hasDistance && distance < 30.0f) ? RISCO : ATENCAO;
  } else if (reading.hasDistance && distance < 30.0f) {
    next = RISCO;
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

  if (!floatActive && sensorShowsAttention) {
    Serial.println("Anomalia: sensor detectou ATENCAO sem boia ativa; verificar boia/acionamento.");
  }

  Serial.print("estado_maquina=");
  Serial.print(stateName(current));
  Serial.print(" | distancia=");
  if (!reading.hasDistance) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distance, 1);
  }
  Serial.print(" | faixa_sensor=");
  Serial.print(distanceClass);
  Serial.print(" | boia=");
  Serial.println(floatActive ? "ativa" : "inativa");

  delay(SENSOR_SAMPLE_INTERVAL_MS);
}
