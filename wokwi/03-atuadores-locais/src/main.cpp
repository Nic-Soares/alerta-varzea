#include <Arduino.h>

static constexpr uint8_t TRIG_PIN = 4;
static constexpr uint8_t ECHO_PIN = 5;
static constexpr uint8_t FLOAT_PIN = 13;

static constexpr uint8_t LED_GREEN = 16;
static constexpr uint8_t LED_YELLOW = 17;
static constexpr uint8_t LED_RED = 18;
static constexpr uint8_t LED_BLUE = 19;
static constexpr uint8_t SIREN_PIN = 21;
static constexpr uint8_t LED_SIREN = 22; // indicador do relé/sirene

enum State { NORMAL, ATENCAO, RISCO };

const char* stateName(State s) {
  switch (s) {
    case NORMAL: return "NORMAL";
    case ATENCAO: return "ATENCAO";
    case RISCO: return "RISCO";
  }
  return "?";
}

float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000UL);
  if (duration == 0) return -1.0f;
  return duration / 58.0f;
}

void updateActuators(State state) {
  digitalWrite(LED_GREEN, state == NORMAL ? HIGH : LOW);
  digitalWrite(LED_YELLOW, state == ATENCAO ? HIGH : LOW);
  digitalWrite(LED_RED, state == RISCO ? HIGH : LOW);
  digitalWrite(SIREN_PIN, state == RISCO ? HIGH : LOW);
  digitalWrite(LED_SIREN, state == RISCO ? HIGH : LOW);
}

void setup() {
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(FLOAT_PIN, INPUT_PULLUP);

  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_BLUE, OUTPUT);
  pinMode(LED_SIREN, OUTPUT);
  pinMode(SIREN_PIN, OUTPUT);

  digitalWrite(TRIG_PIN, LOW);
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_YELLOW, LOW);
  digitalWrite(LED_RED, LOW);
  digitalWrite(LED_BLUE, LOW);
  digitalWrite(LED_SIREN, LOW);
  digitalWrite(SIREN_PIN, LOW);

  Serial.println("03-atuadores-locais: LEDs e sirene (sem rede)");
}

int main_loop_delay_ms = 500;

void loop() {
  static State current = NORMAL;
  static unsigned long blueToggleMs = 0;

  float distance = readDistanceCm();
  bool floatActive = digitalRead(FLOAT_PIN) == LOW;

  State next = current;

  if (floatActive) {
    next = (distance >= 0.0f && distance < 30.0f) ? RISCO : ATENCAO;
  } else if (distance >= 0.0f && distance < 30.0f) {
    next = RISCO;
  } else if (distance >= 0.0f && distance < 80.0f) {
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

  if (!floatActive && distance >= 30.0f && distance < 80.0f) {
    Serial.println("Anomalia: sensor indica ATENCAO sem boia ativa; boia pode ter falhado.");
  }

  updateActuators(current);

  // pisca o LED azul para indicar monitoramento ativo
  if (millis() - blueToggleMs > 250) {
    digitalWrite(LED_BLUE, !digitalRead(LED_BLUE));
    blueToggleMs = millis();
  }

  Serial.print("estado="); Serial.print(stateName(current));
  Serial.print(" | distancia=");
  if (distance < 0) Serial.print("sem_leitura"); else Serial.print(distance,1);
  Serial.print(" | boia="); Serial.print(floatActive ? "ativa" : "inativa");
  Serial.print(" | leds(G/Y/R/B)=");
  Serial.print(digitalRead(LED_GREEN)); Serial.print('/');
  Serial.print(digitalRead(LED_YELLOW)); Serial.print('/');
  Serial.print(digitalRead(LED_RED)); Serial.print('/');
  Serial.print(digitalRead(LED_BLUE)); Serial.print('/');
  Serial.println(digitalRead(LED_SIREN));

  delay(main_loop_delay_ms);
}
