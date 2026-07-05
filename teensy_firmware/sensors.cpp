#include "sensors.h"
#include <math.h>

ThermalSensors::ThermalSensors()
    : _mlx(MLX90614_ADDR, &Wire1), _mlxOk(false) {}

void ThermalSensors::begin() {
    // Configure Wire1 to use alternate back-pad pins before begin()
    Wire1.setSDA(MLX_SDA_PIN);
    Wire1.setSCL(MLX_SCL_PIN);
    Wire1.begin();

    Serial.print("[THERM] MLX90614 init (Wire1 SDA=38 SCL=37)... ");
    if (_mlx.begin() == 0) {
        _mlxOk = true;
        Serial.println("OK");
    } else {
        Serial.println("FAIL — no sensor on Wire1 0x5A (continuing without IR temp)");
    }

    pinMode(THERMISTOR_PIN, INPUT);
    Serial.println("[THERM] thermistor ready on A7 (pin 21)");
}

ThermalRecord ThermalSensors::read() {
    ThermalRecord r;

    if (_mlxOk) {
        r.mlx_object_c  = _mlx.readObjectTempCelsius();
        r.mlx_ambient_c = _mlx.readAmbientTempCelsius();
    } else {
        r.mlx_object_c  = NAN;
        r.mlx_ambient_c = NAN;
    }

    r.thermistor_c = _readThermistorC();
    return r;
}

float ThermalSensors::_readThermistorC() {
    int raw = analogRead(THERMISTOR_PIN);

    // Rail-to-rail readings indicate open or short circuit
    if (raw <= 0 || raw >= 4095) return NAN;

    // Voltage divider: 3.3V → R_fixed → [pin] → NTC → GND
    // R_therm = R_fixed * V_measured / (V_supply - V_measured)
    //         = R_fixed * raw / (4095 - raw)
    float resistance = THERM_R_FIXED * (float)raw / (float)(4095 - raw);

    // Steinhart-Hart Beta equation: 1/T = 1/T0 + (1/B)*ln(R/R0)
    float ln_ratio = logf(resistance / THERM_R0);
    float inv_T    = (1.0f / THERM_T0_K) + (1.0f / THERM_BETA) * ln_ratio;
    return (1.0f / inv_T) - 273.15f;
}
