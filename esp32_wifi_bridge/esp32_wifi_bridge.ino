// esp32_wifi_bridge.ino — WiFi AP transparent bridge for ARROW test stand.
//
// Creates a WiFi access point and TCP server. All bytes are forwarded verbatim
// between the TCP socket and the Teensy 4.1 UART at 921600 baud.
// Uses HardwareSerial(1) (UART1) remapped to GPIO14/15 — UART2 is avoided
// because ESP32-CAM ties GPIO16/17 to PSRAM internally. No packet parsing —
// the Teensy owns all framing and safety.
//
// WIFI_CONN_OUT_PIN (GPIO 13) is driven HIGH while a TCP client is connected.
// The Teensy reads this on BT_CONN_PIN (pin 16) for its dropout watchdog.
//
// Half-open TCP guard: if no bytes flow for ACTIVITY_TIMEOUT_MS, the connection
// is treated as dead and torn down.
//
// Debug: each dbg() call prints to ESP32 USB Serial AND sends '#<msg>\n' over
// TeensySerial so the Teensy forwards it to its own USB Serial as "[ESP] <msg>".
//
// Wiring:
//   ESP32-CAM GPIO 14 (RX) ← Teensy pin 14 (Serial3 TX)
//   ESP32-CAM GPIO 15 (TX) → Teensy pin 15 (Serial3 RX)
//   ESP32-CAM GPIO 13      → Teensy pin 16 (BT_CONN_PIN)

#include <WiFi.h>

// ── Configuration ──────────────────────────────────────────────────────────
static const char*    AP_SSID             = "TestStand";
static const char*    AP_PASS             = "Arrow@2026";
static const uint16_t TCP_PORT            = 8888;
static const int      WIFI_CONN_OUT_PIN   = 13;
static const uint32_t ACTIVITY_TIMEOUT_MS = 10000;

// ── Peripherals ────────────────────────────────────────────────────────────
HardwareSerial TeensySerial(1);  // UART1 remapped: RX=GPIO14, TX=GPIO15
WiFiServer     server(TCP_PORT);
WiFiClient     client;

static uint32_t lastActivityMs = 0;

// ── Debug helper ───────────────────────────────────────────────────────────
// Prints to ESP32 USB Serial and forwards to Teensy USB Serial via UART.
static void dbg(const char* msg) {
    Serial.println(msg);
    TeensySerial.print('#');
    TeensySerial.print(msg);
    TeensySerial.write('\n');
}

static bool clientWasConnected = false;

static void dropClient() {
    if (client) client.stop();
    digitalWrite(WIFI_CONN_OUT_PIN, LOW);
    if (clientWasConnected) {
        dbg("[ESP] client disconnected");
        clientWasConnected = false;
    }
}

void setup() {
    Serial.begin(115200);

    pinMode(WIFI_CONN_OUT_PIN, OUTPUT);
    digitalWrite(WIFI_CONN_OUT_PIN, LOW);

    // Init UART first so dbg() works from here on
    TeensySerial.setRxBufferSize(2048);  // default 256 B fills in 2.8 ms at 921600 baud
    TeensySerial.begin(921600, SERIAL_8N1, 14, 15);
    dbg("[ESP] booting");

    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(AP_SSID, AP_PASS)) {
        dbg("[ESP] softAP() failed — halting");
        while (true) delay(1000);
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "[ESP] AP up: SSID=%s  IP=%s", AP_SSID,
             WiFi.softAPIP().toString().c_str());
    dbg(buf);

    server.begin();
    snprintf(buf, sizeof(buf), "[ESP] TCP server listening on port %u", TCP_PORT);
    dbg(buf);
}

void loop() {
    if (!client || !client.connected()) {
        dropClient();

        client = server.accept();
        if (client) {
            digitalWrite(WIFI_CONN_OUT_PIN, HIGH);
            lastActivityMs = millis();
            clientWasConnected = true;
            char buf[64];
            snprintf(buf, sizeof(buf), "[ESP] client connected from %s",
                     client.remoteIP().toString().c_str());
            dbg(buf);
        }
    }

    if (client && client.connected()) {
        bool active = false;

        // WiFi → Teensy
        while (client.available()) {
            TeensySerial.write((uint8_t)client.read());
            active = true;
        }

        // Teensy → WiFi (batch to reduce TCP overhead)
        if (TeensySerial.available()) {
            uint8_t buf[256];
            int n = 0;
            while (TeensySerial.available() && n < (int)sizeof(buf)) {
                buf[n++] = TeensySerial.read();
            }
            if (client.write(buf, n) < (size_t)n) {
                dbg("[ESP] TCP write short — dropping client");
                dropClient();
            } else {
                active = true;
            }
        }

        if (active) {
            lastActivityMs = millis();
        } else if (millis() - lastActivityMs > ACTIVITY_TIMEOUT_MS) {
            dbg("[ESP] activity timeout — dropping half-open connection");
            dropClient();
        }
    } else {
        // No client — drain Teensy TX to prevent buffer stall
        while (TeensySerial.available()) TeensySerial.read();
    }
}
