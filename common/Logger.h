#pragma once
#include <string>
#include <fstream>
#include <mutex>
#include <cstdint>
#include <atomic>

// Thread-safe CSV logger for per-packet statistics.
// Output columns: seq_num, send_time_us, recv_time_us, delay_ms, dropped
class Logger {
public:
    explicit Logger(const std::string& filename);
    ~Logger();

    // Record a packet event; may be called from any thread
    void logPacket(uint16_t seq_num,
                   uint64_t send_time_us,
                   uint64_t recv_time_us,
                   double   delay_ms,
                   bool     dropped);

    // Print running summary to stdout (thread-safe)
    void printSummary() const;

    // Accessors for live stats (used by HTTP stats endpoint)
    uint64_t totalPackets()  const { return m_total.load(); }
    uint64_t droppedPackets() const { return m_dropped.load(); }
    double   avgDelayMs()    const;
    double   maxDelayMs()    const { return m_max_delay_ms.load(); }
    double   lossPercent()   const;

private:
    mutable std::mutex   m_mutex;
    std::ofstream        m_file;

    std::atomic<uint64_t> m_total{0};
    std::atomic<uint64_t> m_dropped{0};

    // Protected by m_mutex for double precision
    double m_sum_delay_ms = 0.0;

    // Atomic wrapper around double via union trick – use mutex instead
    mutable std::mutex  m_stat_mutex;
    double              m_max_delay_ms_val = 0.0;

    // Atomic approximations for lock-free reads (slightly imprecise – OK for UI)
    std::atomic<double> m_max_delay_ms{0.0};
    std::atomic<double> m_avg_delay_ms{0.0};
};
