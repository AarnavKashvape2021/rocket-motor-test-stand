#pragma once
// shared_state.h — The only mutable state shared between the three tasks.
//
// Everything here is std::atomic because it is written on one core and read on the
// other. Keeping the shared surface this small is deliberate: the ADC task publishes
// counters, the state task publishes the state and the burst window, and the SD task
// only reads. No task mutates another's variables.

#include <atomic>
#include <stdint.h>

// Written by: state task.  Read by: SD task, loop().
extern std::atomic<uint8_t> g_state;

// The full-rate capture window, in micros(). Written by the state task at the instant
// of ignition; both ends are known immediately because STATE_FIRING lasts exactly
// FIRE_CAPTURE_DURATION_S.
//
// The SD task routes frames into the burst file by comparing frame timestamps against
// this window, NOT by watching g_state. That matters: the SD task only wakes when
// frames arrive (~37 times a second), so state-edge polling would misroute up to one
// frame — 26 ms straddling the ignition transient, the single most interesting part of
// the burn. Timestamp routing puts that frame in the binary file every time.
extern std::atomic<uint32_t> g_fireStartUs;
extern std::atomic<uint32_t> g_fireEndUs;
extern std::atomic<bool>     g_burstPending;

// Also written by the state task at T-0, before g_burstPending; read by the SD task for
// the CSV events and the BURST sidecar.
extern std::atomic<uint8_t>  g_fireChannels;  // PYRO_CH1 | PYRO_CH2 bits actually fired
extern std::atomic<uint32_t> g_pulseCutUs;    // micros() when an abort cut the pulse, 0 = full length

// Written by: SD task.  Read by: loop() for the heartbeat.
extern std::atomic<int32_t> g_latestRaw;

// ADC task diagnostics. Written by: ADC task. Read/cleared by: loop().
extern std::atomic<uint32_t> g_sampleCount;    // samples successfully read
extern std::atomic<uint32_t> g_drdyTimeouts;   // DRDY misses
extern std::atomic<uint32_t> g_pgaClipCount;   // samples with STATUS PGA alarm bits set
extern std::atomic<uint32_t> g_refAlmCount;    // samples with STATUS reference alarm set
