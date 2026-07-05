#pragma once
// sensors.h — Non-ADC thermal sensors: DFRobot MLX90614 IR thermometer + NTC thermistor.
//
// MLX90614 (I2C, Wire / I2C0):
//   Pins 18 (SDA) / 19 (SCL) — default Teensy 4.1 Wire bus.
//   MOSFETs are now on pins 22/23, so Wire is free.
//
// NTC Thermistor:
//   Read by ADS1262 as CH_THERMISTOR (AIN4 vs AINCOM, ratiometric AVDD reference).
//   sampler.cpp computes °C via Beta equation and calls updateThermistor() each sample.
//   thermals.read() returns the latest stored value — no blocking I2C or ADC read.

#include <Arduino.h>
#include <Wire.h>
#include <DFRobot_MLX90614.h>
#include "config.h"

struct ThermalRecord {
    float mlx_object_c;   // MLX90614 object temperature (°C); NAN if sensor absent/failed
    float mlx_ambient_c;  // MLX90614 ambient temperature (°C); NAN if sensor absent/failed
    float thermistor_c;   // NTC thermistor temperature (°C); NAN if open/short circuit
};

class ThermalSensors {
public:
    ThermalSensors();

    // Initialize Wire and MLX90614. Non-fatal on MLX failure — logs warning and continues.
    // Call from setup() after Serial.begin().
    void begin();

    // Return the latest thermal snapshot (MLX via I2C, thermistor from last updateThermistor()).
    // Call at THERMAL_INTERVAL_MS cadence from loop().
    ThermalRecord read();

    // Store the latest thermistor temperature (°C) produced by sampler.cpp tick().
    // Called from the main loop whenever a CH_THERMISTOR SampleRecord is dequeued.
    void updateThermistor(float c) { _thermistorC = c; }

    bool mlxOk() const { return _mlxOk; }

private:
    DFRobot_MLX90614_I2C _mlx;
    bool  _mlxOk;
    float _thermistorC;
};
