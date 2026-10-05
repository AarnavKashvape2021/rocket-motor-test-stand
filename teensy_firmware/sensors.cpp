#include "sensors.h"
#include <math.h>

ThermalSensors::ThermalSensors()
    : _mlx(MLX90614_ADDR, &Wire), _mlxOk(false), _thermistorC(NAN) {}

void ThermalSensors::begin() {
    Wire.setSDA(MLX_SDA_PIN);
    Wire.setSCL(MLX_SCL_PIN);
    Wire.begin();

    Serial.print("[THERM] MLX90614 init (Wire SDA=18 SCL=19)... ");
    if (_mlx.begin() == 0) {
        _mlxOk = true;
        Serial.println("OK");
    } else {
        Serial.println("FAIL — no sensor on Wire 0x5A (continuing without IR temp)");
    }

    Serial.println("[THERM] thermistor routed via ADS1262 AIN4 — sampler will provide readings");
}

ThermalRecord ThermalSensors::read() {
    ThermalRecord r;

    if (_mlxOk) {
        r.mlx_object_c  = _mlx.getObjectTempCelsius();
        r.mlx_ambient_c = _mlx.getAmbientTempCelsius();
    } else {
        r.mlx_object_c  = NAN;
        r.mlx_ambient_c = NAN;
    }

    r.thermistor_c = _thermistorC;
    return r;
}
