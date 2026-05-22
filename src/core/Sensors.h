#pragma once

#include <Arduino.h>

struct SensorReading {
	float distanceCm;
	bool hasDistance;
	bool floatActive;
};

void initSensors();
float readDistanceCm();
bool readFloatActive();
SensorReading readSensors();
