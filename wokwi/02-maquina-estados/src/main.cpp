#include <Arduino.h>

enum State { NORMAL, ATENCAO, RISCO };

static constexpr uint8_t TRIG_PIN = 4;
static constexpr uint8_t ECHO_PIN = 5;
static constexpr uint8_t FLOAT_PIN = 13;

const char* stateName(State s) {
  switch (s) {
    case NORMAL: return "NORMAL";
    case ATENCAO: return "ATENCAO";
    case RISCO: return "RISCO";
  }
  return "?";
}

const char* classifyDistance(float distance) {
  if (distance < 0.0f) {
    return "SEM_LEITURA";
  }
  if (distance < 30.0f) {
    return "RISCO";
  }
  if (distance < 80.0f) {
    return "ATENCAO";
  }
  return "NORMAL";
}

bool isAttentionBand(float distance) {
  return distance >= 30.0f && distance < 80.0f;
}

float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000UL);
  if (duration == 0) {
    return -1.0f;
  }

  return duration / 58.0f;
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(FLOAT_PIN, INPUT_PULLUP);
  digitalWrite(TRIG_PIN, LOW);

  Serial.println("02-maquina-estados: validacao de transicoes (NORMAL, ATENCAO, RISCO)");
  Serial.println("colunas: estado_maquina=decisao do sistema | faixa_sensor=leitura bruta | boia=gatilho primario");
}

int main_loop_delay_ms = 1000;

void loop() {
  static State current = NORMAL;

  float distance = readDistanceCm();
  bool floatActive = digitalRead(FLOAT_PIN) == LOW;
  const char* distanceClass = classifyDistance(distance);

  State next = current;
  bool sensorShowsAttention = isAttentionBand(distance);

  // Regra do teste 2:
  // - boia tem prioridade para iniciar ATENCAO
  // - sensor só confirma ATENCAO quando a boia já acordou o sistema
  // - ATENCAO detectado pelo sensor sem boia ativa vira anomalia da boia/acionamento
  if (floatActive) {
    next = (distance >= 0.0f && distance < 30.0f) ? RISCO : ATENCAO;
  } else if (distance >= 0.0f && distance < 30.0f) {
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
  if (distance < 0) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distance, 1);
  }
  Serial.print(" | faixa_sensor=");
  Serial.print(distanceClass);
  Serial.print(" | boia=");
  Serial.println(floatActive ? "ativa" : "inativa");

  delay(main_loop_delay_ms);
}
