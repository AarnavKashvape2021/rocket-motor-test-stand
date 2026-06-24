// esp32_wifi_bridge.ino — WiFi AP transparent bridge for ORBIT test stand.
//
// The ESP32-CAM creates a WiFi access point ("ORBIT-TestStand") and opens a
// TCP server on port 8888. One client at a time is accepted. All bytes are
// forwarded verbatim between the TCP socket and the Teensy 4.1 UART (Serial2,
// GPIO 14 RX / GPIO 15 TX at 921600 baud). No packet parsing is performed —
// the Teensy owns all framing and safety logic.
//
// WIFI_CONN_OUT_PIN (GPIO 13) is driven HIGH while a TCP client is connected
// and LOW otherwise. This is read by the Teensy on its BT_CONN_PIN (pin 20)
// to drive the BT-dropout watchdog (reused here as a TCP-dropout watchdog).
//
// Wiring:
//   ESP32-CAM GPIO 14  →  Teensy pin 15 (Serial3 RX)
//   ESP32-CAM GPIO 15  →  Teensy pin 14 (Serial3 TX)
//   ESP32-CAM GPIO 13  →  Teensy pin 20 (BT_CONN_PIN / WIFI_CONN_PIN)

#include <WiFi.h>

// ── Configuration ──────────────────────────────────────────────────────────
static const char*    AP_SSID           = "ORBIT-TestStand";
static const char*    AP_PASS           = "orbit1234";   // min 8 chars for WPA2
static const uint16_t TCP_PORT          = 8888;
static const int      WIFI_CONN_OUT_PIN = 13;

// ── Peripherals ────────────────────────────────────────────────────────────
// UART2 on GPIO 14 (RX) / 15 (TX) — avoids PSRAM pins 16/17
HardwareSerial TeensySerial(2);
WiFiServer     server(TCP_PORT);
WiFiClient     client;

void setup() {
    pinMode(WIFI_CONN_OUT_PIN, OUTPUT);
    digitalWrite(WIFI_CONN_OUT_PIN, LOW);

    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);

    TeensySerial.begin(921600, SERIAL_8N1, 14, 15);
    server.begin();
}

void loop() {
    // Accept a new client when none is connected
    if (!client || !client.connected()) {
        if (client) client.stop();
        digitalWrite(WIFI_CONN_OUT_PIN, LOW);

        client = server.accept();
        if (client) {
            digitalWrite(WIFI_CONN_OUT_PIN, HIGH);
        }
    }

    if (client && client.connected()) {
        // WiFi → Teensy
        while (client.available()) {
            TeensySerial.write((uint8_t)client.read());
        }

        // Teensy → WiFi (batch reads to reduce TCP overhead)
        if (TeensySerial.available()) {
            uint8_t buf[256];
            int n = 0;
            while (TeensySerial.available() && n < (int)sizeof(buf)) {
                buf[n++] = TeensySerial.read();
            }
            client.write(buf, n);
        }
    } else {
        // Drain Teensy UART to prevent TX buffer stall when no client
        while (TeensySerial.available()) TeensySerial.read();
    }
}
