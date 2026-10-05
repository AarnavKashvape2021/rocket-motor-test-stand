#pragma once
// frame_ring.h — Lock-free single-producer / single-consumer ring of burst frames.
//
// Producer: the ADC task on core 0. Consumer: the SD task on core 1.
// Exactly one task on each side — this is NOT safe with more.
//
// The producer writes samples straight into the ring slot it is going to publish,
// so a completed frame costs one index bump and no memcpy. To keep that safe, the
// ring is considered full at capacity-1 entries: that guarantees the slot the
// producer is filling is never the slot the consumer is reading.
//
// std::atomic with acquire/release is what makes the sample writes visible to the
// other core before the index bump that advertises them. The ESP32's internal SRAM
// is not cached (only external flash/PSRAM is), so no cache maintenance is needed —
// the barriers alone are sufficient.
//
// WHY THE BUFFER IS HEAP-ALLOCATED
// --------------------------------
// As a static array this overflowed dram0_0_seg by ~31 KB: the linker's static data
// segment is a good deal smaller than the DRAM the heap can eventually draw on. Two
// things only become available at runtime — the regions the startup code registers
// with the allocator, and the ~64 KB returned by esp_bt_controller_mem_release().
// init() must therefore be called AFTER that release, and it walks the capacity down
// by halves so a memory-tight build degrades to a shorter stall tolerance instead of
// failing to boot.

#include <atomic>
#include <stdint.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "config.h"
#include "burst_format.h"

class FrameRing {
public:
    // Allocate the frame buffer. Call once from setup(), after the BT memory release
    // and before the ADC task is created. Returns false only if even the smallest
    // ring could not be allocated.
    bool init() {
        for (uint32_t frames = BURST_RING_FRAMES; frames >= MIN_FRAMES; frames >>= 1) {
            void* p = heap_caps_malloc((size_t)frames * sizeof(BurstFrame),
                                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (p != nullptr) {
                _buf      = static_cast<BurstFrame*>(p);
                _capacity = frames;
                _mask     = frames - 1;
                return true;
            }
        }
        return false;
    }

    uint32_t capacity() const { return _capacity; }

    // -- producer side (ADC task, core 0) -----------------------------------

    // The slot currently being filled. Stable until publish() succeeds.
    BurstFrame* writeSlot() {
        return &_buf[_head.load(std::memory_order_relaxed) & _mask];
    }

    // Advertise the filled slot to the consumer.
    // Returns false if the ring was full — the frame is discarded and the same slot
    // is reused for the next one. Never blocks; the ADC task must never stall.
    bool publish() {
        const uint32_t head = _head.load(std::memory_order_relaxed);
        const uint32_t tail = _tail.load(std::memory_order_acquire);
        if ((head - tail) >= (_capacity - 1)) {
            _dropped.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        _head.store(head + 1, std::memory_order_release);
        return true;
    }

    // -- consumer side (SD task, core 1) ------------------------------------

    // Oldest unread frame, or nullptr if the ring is empty.
    // Valid until the matching release().
    BurstFrame* readSlot() {
        const uint32_t tail = _tail.load(std::memory_order_relaxed);
        if (_head.load(std::memory_order_acquire) == tail) return nullptr;
        return &_buf[tail & _mask];
    }

    // Hand the slot back to the producer. Call once per readSlot() that returned non-null.
    void release() {
        _tail.store(_tail.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }

    // -- diagnostics (either side) ------------------------------------------

    uint32_t depth() const {
        return _head.load(std::memory_order_relaxed) - _tail.load(std::memory_order_relaxed);
    }
    uint32_t droppedFrames() const { return _dropped.load(std::memory_order_relaxed); }
    uint32_t consumeDropped() { return _dropped.exchange(0, std::memory_order_relaxed); }

private:
    static constexpr uint32_t MIN_FRAMES = 8;

    BurstFrame*           _buf      = nullptr;
    uint32_t              _capacity = 0;
    uint32_t              _mask     = 0;
    std::atomic<uint32_t> _head{0};
    std::atomic<uint32_t> _tail{0};
    std::atomic<uint32_t> _dropped{0};
};
