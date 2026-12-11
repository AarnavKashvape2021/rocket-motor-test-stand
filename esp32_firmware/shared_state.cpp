// shared_state.cpp — definitions for the cross-task atomics declared in shared_state.h.

#include "shared_state.h"
#include "config.h"

std::atomic<uint8_t>  g_state{STATE_IDLE};

std::atomic<uint32_t> g_fireStartUs{0};
std::atomic<uint32_t> g_fireEndUs{0};
std::atomic<bool>     g_burstPending{false};
std::atomic<uint8_t>  g_fireChannels{0};
std::atomic<uint32_t> g_pulseCutUs{0};

std::atomic<int32_t>  g_latestRaw{0};

std::atomic<uint32_t> g_sampleCount{0};
std::atomic<uint32_t> g_drdyTimeouts{0};
std::atomic<uint32_t> g_pgaClipCount{0};
std::atomic<uint32_t> g_refAlmCount{0};
