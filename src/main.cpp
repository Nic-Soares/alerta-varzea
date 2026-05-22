#include <Arduino.h>

#include "config/Config.h"
#include "core/Sensors.h"

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  initSensors();

  Serial.println("teste-fisico-01: leitura bruta dos sensores");
}

void loop() {
  const SensorReading reading = readSensors();

  Serial.print("distancia_cm=");
  if (!reading.hasDistance) {
    Serial.print("sem_leitura");
  } else {
    Serial.print(reading.distanceCm, 1);
  }

  Serial.print(" | boia=");
  Serial.println(reading.floatActive ? "ativa" : "inativa");

  delay(SENSOR_SAMPLE_INTERVAL_MS);
}
