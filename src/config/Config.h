#pragma once

#include <Arduino.h>

static constexpr uint32_t SERIAL_BAUD_RATE = 115200;
static constexpr uint8_t TRIG_PIN = 22;
static constexpr uint8_t ECHO_PIN = 23;
static constexpr uint8_t FLOAT_PIN = 33;
static constexpr uint32_t ECHO_TIMEOUT_US = 30000UL;
static constexpr uint32_t SENSOR_SAMPLE_INTERVAL_MS = 1000UL;
