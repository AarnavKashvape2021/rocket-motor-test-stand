// gate_timer.ino: a stand-in for the oscilloscope in the ARROW bench checks (B1, B4, B8,
// B9, B11). It times the stand's two MOSFET gate signals with edge interrupts and prints
// every pulse, so you can check the pulse width and that a gate never went HIGH.
//
//   CH1 = J9 gate   (stand DevKit pin D25, net PY1_FIRE, HIGH = fire)
//   CH2 = J10 gate  (stand DevKit pin D26, net PY2_FIRE)
//
// Board: any spare 3.3 V board with an Arduino core. Written for a Raspberry Pi Pico /
// Pico 2W (Earle Philhower core: Tools > Board > Raspberry Pi Pico 2W). Do NOT use the
// stand's own ESP32: this must be a separate board. A 5 V board (Uno) is marginal: a 3.3 V
// gate barely reaches its HIGH threshold.
//
// Wiring (stand battery off while you connect):
//   stand D25 --[1 kΩ]-- Pico GP2      (the resistors protect both boards)
//   stand D26 --[1 kΩ]-- Pico GP3
//   stand GND ---------- Pico GND
// The Pico is powered from the laptop over its own USB cable, which also carries its
// serial output. It is a different COM port from the stand's: typing into the stand's port
// aborts the stand, while this sketch ignores input.
//
// Output, 115200 baud:
//   CH1 HIGH at 123.456789 s
//   CH1 pulse 5000.214 ms (pulse 1)
//   CH2 rose 0.003 ms after CH1             (both gates in one fire, B4 fire 3)
//   CH1 GLITCH: HIGH for only 0.004 ms      (anything under 100 ms)
//   armed 120 s: CH1 pulses 0, CH2 pulses 0, glitches 0   (every 10 s)
// "The scope must not trigger" in a check = both pulse counts stay 0 and no HIGH line
// appears. Accuracy: micros() resolution (1 us on the Pico) and the board crystal
// (~50 ppm, 0.25 ms in 5 s), well inside B4's ±5 ms.

#include <Arduino.h>

#if defined(ESP32)
#define ISR_ATTR IRAM_ATTR
#else
#define ISR_ATTR
#endif

#if defined(ESP32)
static const uint8_t PIN_CH[2] = {32, 33};        // an ESP32 timer: GPIO 3 is its serial RX
#else
static const uint8_t PIN_CH[2] = {2, 3};          // Pico: GP2 = CH1 (J9 gate), GP3 = CH2 (J10 gate)
#endif
static const uint32_t GLITCH_US = 100000;         // a real pulse is seconds long
static const uint32_t TOGETHER_US = 100000;       // two rising edges this close = one fire
static const uint16_t RING = 128;

struct Edge {
    uint32_t t;
    uint8_t ch;
    uint8_t level;
};
static volatile Edge ring[RING];
static volatile uint16_t head = 0;
static volatile uint16_t tail = 0;
static volatile uint32_t lost = 0;

static ISR_ATTR void push(uint8_t ch) {
    const uint32_t t = micros();
    const uint8_t level = digitalRead(PIN_CH[ch]) ? 1 : 0;
    const uint16_t h = head;
    const uint16_t next = (uint16_t)((h + 1) % RING);
    if (next == tail) {
        lost = lost + 1;
        return;
    }
    ring[h].t = t;
    ring[h].ch = ch;
    ring[h].level = level;
    head = next;
}
static ISR_ATTR void isr1() { push(0); }
static ISR_ATTR void isr2() { push(1); }

static bool high[2];
static uint32_t roseAt[2];
static uint32_t pulses[2] = {0, 0};
static uint32_t glitches = 0;
static uint32_t lastSummaryMs = 0;
static uint32_t lastLost = 0;

static void printSeconds(uint32_t us) {
    Serial.print(us / 1000000UL);
    Serial.print('.');
    char frac[8];
    snprintf(frac, sizeof frac, "%06lu", (unsigned long)(us % 1000000UL));
    Serial.print(frac);
}

static void printMs(uint32_t us) {
    Serial.print(us / 1000UL);
    Serial.print('.');
    char frac[6];
    snprintf(frac, sizeof frac, "%03lu", (unsigned long)(us % 1000UL));
    Serial.print(frac);
}

static void onEdge(const Edge& e) {
    const uint8_t ch = e.ch;
    const uint8_t other = ch ^ 1;
    if (e.level == 1) {
        if (high[ch]) {                       // HIGH again without a LOW seen: a sub-us blip
            glitches++;
            Serial.print("CH");
            Serial.print(ch + 1);
            Serial.println(" GLITCH: an edge pair too short to time");
            return;
        }
        high[ch] = true;
        roseAt[ch] = e.t;
        Serial.print("CH");
        Serial.print(ch + 1);
        Serial.print(" HIGH at ");
        printSeconds(e.t);
        Serial.println(" s");
        if (high[other] && (uint32_t)(e.t - roseAt[other]) < TOGETHER_US) {
            Serial.print("CH");
            Serial.print(ch + 1);
            Serial.print(" rose ");
            printMs(e.t - roseAt[other]);
            Serial.print(" ms after CH");
            Serial.println(other + 1);
        }
        return;
    }
    if (!high[ch]) {                          // LOW again without a HIGH seen: a sub-us blip
        glitches++;
        Serial.print("CH");
        Serial.print(ch + 1);
        Serial.println(" GLITCH: an edge pair too short to time");
        return;
    }
    high[ch] = false;
    const uint32_t width = e.t - roseAt[ch];
    if (width < GLITCH_US) {
        glitches++;
        Serial.print("CH");
        Serial.print(ch + 1);
        Serial.print(" GLITCH: HIGH for only ");
        printMs(width);
        Serial.println(" ms");
        return;
    }
    pulses[ch]++;
    Serial.print("CH");
    Serial.print(ch + 1);
    Serial.print(" pulse ");
    printMs(width);
    Serial.print(" ms (pulse ");
    Serial.print(pulses[ch]);
    Serial.println(")");
}

void setup() {
    Serial.begin(115200);
    const uint32_t waitStart = millis();
    while (!Serial && millis() - waitStart < 3000) {}
    for (uint8_t ch = 0; ch < 2; ch++) {
        pinMode(PIN_CH[ch], INPUT_PULLDOWN);   // a disconnected probe reads LOW, not noise
        high[ch] = digitalRead(PIN_CH[ch]) != 0;
        roseAt[ch] = micros();
    }
    attachInterrupt(digitalPinToInterrupt(PIN_CH[0]), isr1, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_CH[1]), isr2, CHANGE);
    Serial.print("ARROW gate timer: CH1 = J9 gate on pin ");
    Serial.print(PIN_CH[0]);
    Serial.print(", CH2 = J10 gate on pin ");
    Serial.println(PIN_CH[1]);
    for (uint8_t ch = 0; ch < 2; ch++) {
        if (high[ch]) {
            Serial.print("!! CH");
            Serial.print(ch + 1);
            Serial.println(" is HIGH at start: the gate is on, or the wiring is wrong");
        }
    }
}

void loop() {
    while (tail != head) {
        Edge e;
        e.t = ring[tail].t;
        e.ch = ring[tail].ch;
        e.level = ring[tail].level;
        tail = (uint16_t)((tail + 1) % RING);
        onEdge(e);
    }
    if (lost != lastLost) {
        lastLost = lost;
        Serial.print("!! ");
        Serial.print(lost);
        Serial.println(" edges lost (more than the buffer between prints): treat as glitches");
    }
    if (millis() - lastSummaryMs >= 10000) {
        lastSummaryMs = millis();
        Serial.print("armed ");
        Serial.print(millis() / 1000);
        Serial.print(" s: CH1 pulses ");
        Serial.print(pulses[0]);
        Serial.print(", CH2 pulses ");
        Serial.print(pulses[1]);
        Serial.print(", glitches ");
        Serial.println(glitches + lost);
    }
}
