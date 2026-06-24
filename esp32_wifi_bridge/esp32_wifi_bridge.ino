// esp32_wifi_bridge.ino — WiFi AP transparent bridge for ORBIT test stand.
//
// The ESP32-CAM creates a WiFi access point ("TestStand") and opens a
// TCP server on port 8888. One client at a time is accepted. All bytes are
// forwarded verbatim between the TCP socket and the Teensy 4.1 UART (Serial2,
// GPIO 14 RX / GPIO 15 TX at 921600 baud). No packet parsing is performed —
// the Teensy owns all framing and safety logic.
//
// WIFI_CONN_OUT_PIN (GPIO 13) is driven HIGH while a TCP client is connected
// and LOW otherwise. The Teensy reads this on BT_CONN_PIN (pin 20) to drive
// its 5-second dropout watchdog (disarms if LOW for > BT_DROPOUT_DISARM_S).
//
// Half-open TCP guard: if no bytes flow in either direction for
// ACTIVITY_TIMEOUT_MS, the connection is treated as dead and torn down.
// This handles WiFi range loss without a clean TCP disconnect.
//
// Wiring:
//   ESP32-CAM GPIO 14  →  Teensy pin 15 (Serial3 RX)
//   ESP32-CAM GPIO 15  →  Teensy pin 14 (Serial3 TX)
//   ESP32-CAM GPIO 13  →  Teensy pin 20 (BT_CONN_PIN / WIFI_CONN_PIN)

#include <WiFi.h>

// ── Configuration ──────────────────────────────────────────────────────────
static const char*    AP_SSID              = "TestStand";
static const char*    AP_PASS              = "Arrow@2026";   // min 8 chars for WPA2
static const uint16_t TCP_PORT             = 8888;
static const int      WIFI_CONN_OUT_PIN    = 13;
static const uint32_t ACTIVITY_TIMEOUT_MS  = 3000;  // drop half-open connections after 3s silence

// ── Peripherals ────────────────────────────────────────────────────────────
// UART2 on GPIO 14 (RX) / 15 (TX) — avoids PSRAM pins 16/17
HardwareSerial TeensySerial(2);
WiFiServer     server(TCP_PORT);
WiFiClient     client;

static uint32_t lastActivityMs = 0;

static void dropClient() {
    client.stop();
    digitalWrite(WIFI_CONN_OUT_PIN, LOW);
}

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
        dropClient();

        client = server.accept();
        if (client) {
            digitalWrite(WIFI_CONN_OUT_PIN, HIGH);
            lastActivityMs = millis();
        }
    }

    if (client && client.connected()) {
        bool active = false;

        // WiFi → Teensy
        while (client.available()) {
            TeensySerial.write((uint8_t)client.read());
            active = true;
        }

        // Teensy → WiFi (batch reads to reduce TCP overhead)
        if (TeensySerial.available()) {
            uint8_t buf[256];
            int n = 0;
            while (TeensySerial.available() && n < (int)sizeof(buf)) {
                buf[n++] = TeensySerial.read();
            }
            client.write(buf, n);
            active = true;
        }

        if (active) {
            lastActivityMs = millis();
        } else if (millis() - lastActivityMs > ACTIVITY_TIMEOUT_MS) {
            // No data for 3 s — treat as dead connection (half-open TCP guard)
            dropClient();
        }
    } else {
        // Drain Teensy UART to prevent TX buffer stall when no client
        while (TeensySerial.available()) TeensySerial.read();
    }
}
