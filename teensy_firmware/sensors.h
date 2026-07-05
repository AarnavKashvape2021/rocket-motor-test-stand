#pragma once
// sensors.h — Non-ADC thermal sensors: DFRobot MLX90614 IR thermometer + NTC thermistor.
//
// MLX90614 (I2C, Wire1):
//   Wire1 is used because Wire (18/19) conflicts with MOSFET gates and Wire1 default
//   (24/25) conflicts with ADS1262 DRDY/START. Wire1 alternate pins (37=SCL, 38=SDA)
//   are on the Teensy 4.1 back solderpads.
//
// NTC Thermistor:
//   Circuit: 3.3V → R_fixed(10kΩ) → THERMISTOR_PIN (A7=pin21) → NTC(10kΩ@25°C) → GND
//   Converts ADC counts to °C via Beta equation (B=3950 default, verify against datasheet).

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

    // Initialize Wire1 and MLX90614. Non-fatal on MLX failure — logs warning and continues.
    // Call from setup() after Serial.begin().
    void begin();

    // Sample all thermal sensors and return a ThermalRecord.
    // Call at THERMAL_INTERVAL_MS cadence from loop().
    ThermalRecord read();

    bool mlxOk() const { return _mlxOk; }

private:
    DFRobot_MLX90614_I2C _mlx;
    bool _mlxOk;

    float _readThermistorC();
};
