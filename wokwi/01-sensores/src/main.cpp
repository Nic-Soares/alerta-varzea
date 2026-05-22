#include <Arduino.h>

static constexpr uint8_t TRIG_PIN = 4;
static constexpr uint8_t ECHO_PIN = 5;
static constexpr uint8_t FLOAT_PIN = 13;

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

  Serial.println("01-sensores: leitura bruta dos sensores");
}

void loop() {
  float distance = readDistanceCm();
  bool floatActive = digitalRead(FLOAT_PIN) == LOW;

  Serial.print("distancia_cm=");
  if (distance < 0) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(distance, 1);
  }

  Serial.print(" | boia=");
  Serial.println(floatActive ? "ativa" : "inativa");

  delay(1000);
}
