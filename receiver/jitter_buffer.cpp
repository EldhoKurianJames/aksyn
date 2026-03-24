#include "jitter_buffer.h"
#include <algorithm>

JitterBuffer::JitterBuffer() = default;

bool JitterBuffer::push(AudioPacket packet, double delay_ms) {
    // Hard drop: packet is too old to be useful
    if (delay_ms > MAX_DELAY_MS) {
        m_dropped_late.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    std::lock_guard<std::mutex> lk(m_mutex);

    // First packet ever: initialise expected sequence counter
    if (!m_initialized) {
        m_next_seq    = packet.header.sequence_number;
        m_initialized = true;
    }

    // Discard packets older than what we still need
    uint16_t seq = packet.header.sequence_number;
    int16_t  diff = static_cast<int16_t>(seq - m_next_seq); // handles uint16 wrap
    if (diff < 0) {
        // Already past this packet's play-out time
        m_dropped_late.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    for (const auto& bp : m_buffer) {
        if (bp.seq_num == seq) return false;
    }

    if (static_cast<int>(m_buffer.size()) >= MAX_BUFFER_DEPTH * 2) {
        m_buffer.pop_front();
        m_next_seq++;
    }

    insertSorted({ seq, std::move(packet.samples) });
    m_received_frames.fetch_add(1, std::memory_order_relaxed);
    adaptDepth(delay_ms);
    if (!m_ready.load(std::memory_order_acquire)) {
        if (static_cast<int>(m_buffer.size()) >= m_target_depth.load()) {
            m_ready.store(true, std::memory_order_release);
        }
    }

    return true;
}

std::vector<int16_t> JitterBuffer::pop() {
    if (!m_ready.load(std::memory_order_acquire)) {
        m_silence_frames.fetch_add(1, std::memory_order_relaxed);
        return std::vector<int16_t>(FRAMES_SILENCE, 0);
    }

    std::lock_guard<std::mutex> lk(m_mutex);
    m_played_frames.fetch_add(1, std::memory_order_relaxed);

    if (!m_buffer.empty() && m_buffer.front().seq_num == m_next_seq) {
        auto samples = std::move(m_buffer.front().samples);
        m_buffer.pop_front();
        m_next_seq++;
        samples.resize(FRAMES_PER_PACKET, 0);
        return samples;
    }

    if (!m_buffer.empty()) {
        
        m_next_seq++;
        m_silence_frames.fetch_add(1, std::memory_order_relaxed);
        return std::vector<int16_t>(FRAMES_PER_PACKET, 0);
    }

    m_silence_frames.fetch_add(1, std::memory_order_relaxed);
    return std::vector<int16_t>(FRAMES_PER_PACKET, 0);
}

void JitterBuffer::insertSorted(BufferedPacket bp) {
    auto it = std::lower_bound(
        m_buffer.begin(), m_buffer.end(), bp.seq_num,
        [](const BufferedPacket& a, uint16_t seq) {
            return static_cast<int16_t>(a.seq_num - seq) < 0;
        });
    m_buffer.insert(it, std::move(bp));
}

void JitterBuffer::adaptDepth(double delay_ms) {
    constexpr double ALPHA = 0.1;
    m_ema_delay_ms  = (1.0 - ALPHA) * m_ema_delay_ms  + ALPHA * delay_ms;
    double jitter   = std::abs(delay_ms - m_ema_delay_ms);
    m_ema_jitter_ms = (1.0 - ALPHA) * m_ema_jitter_ms + ALPHA * jitter;
    m_avg_jitter_ms.store(m_ema_jitter_ms, std::memory_order_relaxed);

    int desired = INIT_BUFFER_DEPTH + static_cast<int>(m_ema_jitter_ms / 5.0);
    desired = std::clamp(desired, MIN_BUFFER_DEPTH, MAX_BUFFER_DEPTH);
    m_target_depth.store(desired, std::memory_order_relaxed);
}

int JitterBuffer::currentDepth() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return static_cast<int>(m_buffer.size());
}
