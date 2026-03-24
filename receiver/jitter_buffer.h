#pragma once
#include "../common/Packet.h"
#include <deque>
#include <mutex>
#include <vector>
#include <cstdint>
#include <atomic>

// ---------------------------------------------------------------------------
// Adaptive Jitter Buffer
//
// Sits between the UDP receiver thread and the PortAudio playback callback.
// Thread-safe: push() and pop() may be called from different threads.
//
// Behaviour:
//   - push(): insert packet in seq-order; drop if delay > MAX_DELAY_MS.
//   - pop():  return the next expected frame or a silence frame if missing.
//   - Adaptive: enlarges target depth when jitter rises; shrinks when stable.
// ---------------------------------------------------------------------------
class JitterBuffer {
public:
    static constexpr double MAX_DELAY_MS     = 100.0;   // hard drop threshold
    static constexpr int    FRAMES_SILENCE   = FRAMES_PER_PACKET;
    static constexpr int    MIN_BUFFER_DEPTH = 12;      // frames (~60ms)
    static constexpr int    MAX_BUFFER_DEPTH = 30;      // frames (~150ms)
    static constexpr int    INIT_BUFFER_DEPTH = 15;     // startup fill target (~75ms)

    JitterBuffer();

    // Insert a received packet (called from UDP receiver thread).
    // Returns false if the packet was dropped (late, duplicate, or overflow).
    bool push(AudioPacket packet, double delay_ms);

    // Retrieve the next frame for playback (called from PortAudio callback).
    // Always returns FRAMES_PER_PACKET samples.
    // Fills with silence if the expected packet is absent.
    std::vector<int16_t> pop();

    // True once the initial buffer depth has been reached
    bool isReady() const { return m_ready.load(std::memory_order_acquire); }

    // ----- Live stats (approximate – no locking) -----
    int      currentDepth()    const;
    int      targetDepth()     const { return m_target_depth.load(); }
    double   avgJitterMs()     const { return m_avg_jitter_ms.load(); }
    uint64_t droppedLate()     const { return m_dropped_late.load(); }
    uint64_t silenceFrames()   const { return m_silence_frames.load(); }
    uint64_t receivedFrames()  const { return m_received_frames.load(); }
    uint64_t playedFrames()    const { return m_played_frames.load(); }

private:
    struct BufferedPacket {
        uint16_t             seq_num;
        std::vector<int16_t> samples;
    };

    // Insert maintaining ascending seq_num order
    void insertSorted(BufferedPacket bp);

    // Adapt buffer depth based on recent jitter measurement
    void adaptDepth(double delay_ms);

    mutable std::mutex     m_mutex;
    std::deque<BufferedPacket> m_buffer; // ordered by seq_num
    uint16_t               m_next_seq   = 0;
    bool                   m_initialized = false; // first packet seen

    std::atomic<bool>      m_ready{false};
    std::atomic<int>       m_target_depth{INIT_BUFFER_DEPTH};

    // Jitter estimation (exponential moving average of |delay - avg_delay|)
    double m_ema_delay_ms  = 0.0;
    double m_ema_jitter_ms = 0.0;
    std::atomic<double> m_avg_jitter_ms{0.0};

    // Statistics
    std::atomic<uint64_t> m_dropped_late{0};
    std::atomic<uint64_t> m_silence_frames{0};
    std::atomic<uint64_t> m_received_frames{0};
    std::atomic<uint64_t> m_played_frames{0};
};
