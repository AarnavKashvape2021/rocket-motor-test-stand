// shared_state.cpp — definitions for the cross-task atomics declared in shared_state.h.

#include "shared_state.h"
#include "config.h"

std::atomic<uint8_t>  g_state{STATE_WAIT_LINK};
std::atomic<bool>     g_quiet{false};

std::atomic<uint32_t> g_captureStartUs{0};
std::atomic<uint32_t> g_fireStartUs{0};
std::atomic<uint32_t> g_fireEndUs{0};
std::atomic<bool>     g_burstPending{false};
std::atomic<uint8_t>  g_fireChannels{0};
std::atomic<uint32_t> g_pulseCutUs{0};

std::atomic<bool>     g_adcRunning{false};
std::atomic<uint32_t> g_sampleTotal{0};
std::atomic<uint32_t> g_drdyTimeouts{0};
std::atomic<uint32_t> g_pgaClipCount{0};
std::atomic<uint32_t> g_refAlmCount{0};
std::atomic<uint16_t> g_lcN{0};
std::atomic<int32_t>  g_lcMean{0};
std::atomic<int32_t>  g_lcMin{0};
std::atomic<int32_t>  g_lcMax{0};
std::atomic<uint16_t> g_adcSps{0};

std::atomic<int32_t>  g_latestRaw{0};
std::atomic<uint32_t> g_ringDrops{0};
std::atomic<uint16_t> g_sdMaxStallMs{0};

std::atomic<int32_t>  g_tareOffset{0};
std::atomic<float>    g_calScale{DEFAULT_N_PER_COUNT};
std::atomic<bool>     g_tareRequest{false};
std::atomic<bool>     g_calRequest{false};
std::atomic<int32_t>  g_calReqOffset{0};
std::atomic<float>    g_calReqScale{0.0f};

std::atomic<uint32_t> g_transferUntilMs{0};
std::atomic<uint32_t> g_unixAtBoot{0};
