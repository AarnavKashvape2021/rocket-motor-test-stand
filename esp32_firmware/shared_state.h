#pragma once
// shared_state.h — The mutable state shared between tasks, all std::atomic because it is
// written on one core and read on the other. Each variable has exactly one writer.

#include <atomic>
#include <stdint.h>

// Written by: state task (StandCore).  Read by: SD task, diag task, comms task.
extern std::atomic<uint8_t> g_state;
extern std::atomic<bool>    g_quiet;          // radio-quiet window: comms sends only forced frames

// The full-rate capture window, micros() clock. Written by the state task through
// FirmwareHw::openCapture() at T - PRETRIGGER, revoked (end pulled in) on abort.
// The SD task routes frames into the burst file by timestamp overlap with
// [g_captureStartUs, g_fireEndUs], never by watching g_state: polling the state would
// misroute up to one frame, the one straddling the pre-trigger or the ignition.
extern std::atomic<uint32_t> g_captureStartUs;   // pre-trigger start
extern std::atomic<uint32_t> g_fireStartUs;      // gate-on (planned, then actual)
extern std::atomic<uint32_t> g_fireEndUs;
extern std::atomic<bool>     g_burstPending;
extern std::atomic<uint8_t>  g_fireChannels;     // PYRO_CH1 | PYRO_CH2 bits latched at FIRE
extern std::atomic<uint32_t> g_pulseCutUs;       // micros() when an abort cut the pulse, 0 = full

// ADC task -> everyone. Counters are cumulative since boot (STATUS reports totals).
extern std::atomic<bool>     g_adcRunning;
extern std::atomic<uint32_t> g_sampleTotal;
extern std::atomic<uint32_t> g_drdyTimeouts;
extern std::atomic<uint32_t> g_pgaClipCount;
extern std::atomic<uint32_t> g_refAlmCount;
// The last full second of samples: count, mean, min, max (raw counts, untared).
extern std::atomic<uint16_t> g_lcN;
extern std::atomic<int32_t>  g_lcMean;
extern std::atomic<int32_t>  g_lcMin;
extern std::atomic<int32_t>  g_lcMax;
extern std::atomic<uint16_t> g_adcSps;            // measured over the last second

// SD task -> everyone.
extern std::atomic<int32_t>  g_latestRaw;
extern std::atomic<uint32_t> g_ringDrops;
extern std::atomic<uint16_t> g_sdMaxStallMs;

// Calibration in use (offset = tare). Written by the SD task, which owns the logger, when
// it applies a TARE or SET_CALIB request at a frame boundary.
extern std::atomic<int32_t>  g_tareOffset;
extern std::atomic<float>    g_calScale;
// Requests to the SD task (one writer each: the state task for tare, comms for calib).
extern std::atomic<bool>     g_tareRequest;
extern std::atomic<bool>     g_calRequest;
extern std::atomic<int32_t>  g_calReqOffset;
extern std::atomic<float>    g_calReqScale;

// Comms task -> state task: a file transfer ran recently (ARM waits for it).
extern std::atomic<uint32_t> g_transferUntilMs;
// Wall clock from the app (SET_TIME): unix seconds at millis() == 0.
extern std::atomic<uint32_t> g_unixAtBoot;
