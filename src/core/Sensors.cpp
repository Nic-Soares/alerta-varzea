#include "core/Sensors.h"

#include "config/Config.h"

void initSensors() {
	pinMode(TRIG_PIN, OUTPUT);
	pinMode(ECHO_PIN, INPUT);
	pinMode(FLOAT_PIN, INPUT_PULLUP);
	digitalWrite(TRIG_PIN, LOW);
}

float readDistanceCm() {
	digitalWrite(TRIG_PIN, LOW);
	delayMicroseconds(2);
	digitalWrite(TRIG_PIN, HIGH);
	delayMicroseconds(10);
	digitalWrite(TRIG_PIN, LOW);

	const unsigned long duration = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
	if (duration == 0) {
		return -1.0f;
	}

	return duration / 58.0f;
}

bool readFloatActive() {
	return digitalRead(FLOAT_PIN) == LOW;
}

SensorReading readSensors() {
	const float distanceCm = readDistanceCm();
	return {
			distanceCm,
			distanceCm >= 0.0f,
			readFloatActive(),
	};
}
