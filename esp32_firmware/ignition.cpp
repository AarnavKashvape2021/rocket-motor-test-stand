// ignition.cpp — MOSFET gate control with a GPTimer-interrupt pulse cutoff.

#include "ignition.h"
#include "soc/gpio_struct.h"

static_assert(MOSFET_GATE_PIN < 32 && MOSFET_GATE_PIN_2 < 32,
              "the ISR cuts the gates through GPIO.out_w1tc, which covers GPIO0-31");
static constexpr uint32_t GATE_BITS = (1UL << MOSFET_GATE_PIN) | (1UL << MOSFET_GATE_PIN_2);

void Ignition::begin() {
    // SAFETY: write the level before switching the pin to an output, so the pin never
    // drives a stale HIGH for the instant between pinMode() and digitalWrite().
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    pinMode(MOSFET_GATE_PIN,        OUTPUT);
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    pinMode(MOSFET_GATE_PIN_2,      OUTPUT);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    _isFiring  = false;
    _fireEndMs = 0;

    if (_timer != nullptr) return;
    gptimer_config_t cfg = {};
    cfg.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    cfg.direction = GPTIMER_COUNT_UP;
    cfg.resolution_hz = 1000000;               // 1 us per count
    gptimer_handle_t t = nullptr;
    if (gptimer_new_timer(&cfg, &t) != ESP_OK) return;   // cutoffReady() stays false
    gptimer_event_callbacks_t cbs = {};
    cbs.on_alarm = &Ignition::_onAlarm;
    if (gptimer_register_event_callbacks(t, &cbs, this) != ESP_OK || gptimer_enable(t) != ESP_OK) {
        gptimer_del_timer(t);
        return;
    }
    _timer = t;
}

bool IRAM_ATTR Ignition::_onAlarm(gptimer_handle_t, const gptimer_alarm_event_data_t*, void* ctx) {
    GPIO.out_w1tc = GATE_BITS;                 // both gates LOW, straight to the register
    static_cast<Ignition*>(ctx)->_isFiring = false;
    return false;                              // no higher-priority task woken
}

void Ignition::_stopTimer() {
    if (_timer != nullptr && _running) {
        gptimer_stop(_timer);
        _running = false;
    }
}

bool Ignition::fire(uint16_t pulseMs, uint8_t channelMask) {
    if (_isFiring) return false;
    channelMask &= (PYRO_CH1 | PYRO_CH2);
    if (channelMask == 0 || _timer == nullptr || pulseMs == 0) return false;
    _stopTimer();
    // Arm the cutoff BEFORE energising the gates. If any step fails, the gates were never live.
    gptimer_alarm_config_t alarm = {};
    alarm.alarm_count = (uint64_t)pulseMs * 1000ULL;
    alarm.flags.auto_reload_on_alarm = false;
    if (gptimer_set_raw_count(_timer, 0) != ESP_OK || gptimer_set_alarm_action(_timer, &alarm) != ESP_OK ||
        gptimer_start(_timer) != ESP_OK) {
        return false;
    }
    _running = true;
    _isFiring = true;
    _fireEndMs = millis() + pulseMs;
    if (channelMask & PYRO_CH1) digitalWrite(MOSFET_GATE_PIN,   HIGH);
    if (channelMask & PYRO_CH2) digitalWrite(MOSFET_GATE_PIN_2, HIGH);
    return true;
}

void Ignition::update() {
    // Backup for the ISR. Normally the alarm has already cleared _isFiring.
    if (_isFiring && (int32_t)(millis() - _fireEndMs) >= 0) forceSafe();
    if (!_isFiring && _running) _stopTimer();
}

void Ignition::forceSafe() {
    // Gates first, then the timer: the pins go safe before anything that could fail.
    GPIO.out_w1tc = GATE_BITS;
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    _isFiring  = false;
    _fireEndMs = 0;
    _stopTimer();
}
