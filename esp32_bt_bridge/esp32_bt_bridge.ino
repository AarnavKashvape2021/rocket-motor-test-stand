// esp32_bt_bridge.ino — ARROW Bluetooth bridge for ESP32-CAM.
// Target: AI-Thinker ESP32-CAM (classic ESP32 chip), Arduino ESP32 core >= 2.x
//
// This sketch is a transparent byte bridge: it forwards raw ARROW protocol
// packets between the Teensy 4.1 (via UART2) and the desktop app (via BT SPP).
// No packet parsing or protocol logic lives here — the Teensy owns all of that.
//
// Wiring (ESP32-CAM → Teensy 4.1):
//   GPIO 14 (UART2 RX) ← Teensy pin 1 (Serial1 TX)   cross-wired
//   GPIO 15 (UART2 TX) → Teensy pin 0 (Serial1 RX)   cross-wired
//   GPIO 13 (BT_CONN)  → Teensy pin 20 (BT_CONN_PIN) + 10kΩ pull-down to GND
//   GND ────────────── GND (common ground required)
//
// Note: GPIO 16/17 on the ESP32-CAM are PSRAM CS/CLK — do NOT use for UART.
// GPIO 14/15 are the SD card CLK/CMD pins on this module; they are safe to
// repurpose as UART when the ESP32-CAM's onboard SD slot is not mounted.
//
// Bluetooth device name: "ARROW-TestStand"  (must match desktop app pairing)
// BT baud to desktop: 115200 (hardcoded in desktop_app/core/comms.py)
// UART baud to Teensy: 921600 (must match UART_ESP32_BAUD in teensy_firmware/config.h)

#include <BluetoothSerial.h>

#if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED)
#  error "Bluetooth Classic is not enabled. Use the original ESP32 or ESP32-S3, not C3/C6/H2."
#endif

BluetoothSerial SerialBT;

// GPIO that signals BT connection status to the Teensy.
// HIGH = desktop BT client connected; LOW = disconnected.
static constexpr int BT_CONN_OUT_PIN = 13;

// UART2 to Teensy — remapped away from default GPIO 16/17 (PSRAM on ESP32-CAM).
// RX = GPIO 14, TX = GPIO 15.
static HardwareSerial TeensySerial(2);

static constexpr uint32_t TEENSY_BAUD = 921600;

static bool lastConnected = false;

void setup() {
    // BT connection status output — start LOW (not connected)
    pinMode(BT_CONN_OUT_PIN, OUTPUT);
    digitalWrite(BT_CONN_OUT_PIN, LOW);

    // Bluetooth Classic SPP — advertise as "ARROW-TestStand"
    SerialBT.begin("ARROW-TestStand");

    // UART2 to Teensy with explicit pin mapping (avoids PSRAM conflict)
    TeensySerial.begin(TEENSY_BAUD, SERIAL_8N1, 14, 15);  // RX=GPIO14, TX=GPIO15
}

void loop() {
    // ── Track BT connect/disconnect ──────────────────────────────────────────
    bool connected = SerialBT.connected();
    if (connected != lastConnected) {
        lastConnected = connected;
        digitalWrite(BT_CONN_OUT_PIN, connected ? HIGH : LOW);
        // Teensy's 3-second BT dropout watchdog handles disarm automatically
        // when the pin goes LOW — no extra signaling needed.
    }

    // ── Desktop BT → Teensy UART ─────────────────────────────────────────────
    int btAvail = SerialBT.available();
    while (btAvail-- > 0) {
        TeensySerial.write((uint8_t)SerialBT.read());
    }

    // ── Teensy UART → Desktop BT ─────────────────────────────────────────────
    // Discard bytes when not connected — prevents Teensy Serial1 TX buffer
    // from filling up and stalling the Teensy's main loop.
    int uartAvail = TeensySerial.available();
    while (uartAvail-- > 0) {
        uint8_t b = (uint8_t)TeensySerial.read();
        if (connected) SerialBT.write(b);
    }
}
