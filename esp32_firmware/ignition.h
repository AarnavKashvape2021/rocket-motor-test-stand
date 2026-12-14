#pragma once
// ignition.h — MOSFET gate control for the two pyro channels.
//
// PCB rev A: gates on GPIO25 (J9) and GPIO26 (J10), low-side CSD16327Q3 NexFETs on the
// pyro bus behind the arm key. Continuity sensing lives in PyroSense, not here.
//
// SAFETY INVARIANTS (must never be violated):
//   - Both gates are driven OUTPUT LOW in begin(), which runs as the very first
//     statement of setup(). The external 10k pull-downs (R73/R77) hold them LOW during
//     boot and reset, before any firmware runs at all.
//   - forceSafe() pulls both gates LOW immediately, regardless of firing state.
//   - fire() is a no-op if already firing (no re-entrant/extended pulse), and refuses
//     unless the hardware cutoff is armed BEFORE the gates go HIGH.
//
// PULSE CUTOFF IS A HARDWARE TIMER INTERRUPT
// ------------------------------------------
// With WiFi on, the IDF's WiFi task (priority 23, core 0) outranks every task this
// firmware owns, including the esp_timer service task the cutoff used before. A busy
// radio could therefore have stretched a live pulse. The cutoff is now a GPTimer alarm
// whose ISR (in IRAM) writes the gates LOW straight to the GPIO W1TC register: nothing
// but a higher-priority interrupt can delay it. update() still polls millis() from the
// state task as a redundant backup. Rationale and bench check: wireless spec 12, B4.

#include <Arduino.h>
#include "driver/gptimer.h"
#include "config.h"

class Ignition {
public:
    // Call as the first statement of setup(). Drives both gates OUTPUT LOW and creates
    // the cutoff timer. Safety-critical.
    void begin();

    // True once begin() created and enabled the GPTimer. Without it fire() refuses and
    // the stand raises FAULT CUTOFF_TIMER.
    bool cutoffReady() const { return _timer != nullptr; }

    // Gates in channelMask (PYRO_CH1 | PYRO_CH2) HIGH for pulseMs, then the ISR cuts them.
    // Refuses (false, gates untouched) if already firing, mask empty, or the timer can't
    // be armed. Returns true only if the gates went live.
    bool fire(uint16_t pulseMs, uint8_t channelMask);

    // Redundant backup for the GPTimer cutoff. Call from the state task tick.
    void update();

    // Emergency safe: both gates LOW immediately, timer stopped. Any task context.
    void forceSafe();

    bool isFiring() const { return _isFiring; }

private:
    volatile bool    _isFiring = false;
    uint32_t         _fireEndMs = 0;
    gptimer_handle_t _timer = nullptr;
    bool             _running = false;

    static bool IRAM_ATTR _onAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t* edata,
                                   void* ctx);
    void _stopTimer();
};
