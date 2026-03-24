#include "Logger.h"
#include <iostream>
#include <iomanip>

Logger::Logger(const std::string& filename) {
    m_file.open(filename);
    if (m_file.is_open()) {
        m_file << "seq_num,send_time_us,recv_time_us,delay_ms,dropped\n";
        m_file.flush();
    } else {
        std::cerr << "[Logger] Could not open log file: " << filename << "\n";
    }
}

Logger::~Logger() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file.is_open()) {
        m_file.flush();
        m_file.close();
    }
}

void Logger::logPacket(uint16_t seq_num,
                       uint64_t send_time_us,
                       uint64_t recv_time_us,
                       double   delay_ms,
                       bool     dropped) {
    m_total.fetch_add(1, std::memory_order_relaxed);
    if (dropped) m_dropped.fetch_add(1, std::memory_order_relaxed);

    // Update running stats under mutex (double precision required)
    {
        std::lock_guard<std::mutex> lock(m_stat_mutex);
        m_sum_delay_ms += delay_ms;
        if (delay_ms > m_max_delay_ms_val) {
            m_max_delay_ms_val = delay_ms;
            m_max_delay_ms.store(delay_ms, std::memory_order_relaxed);
        }
        uint64_t n = m_total.load(std::memory_order_relaxed);
        if (n > 0) {
            m_avg_delay_ms.store(m_sum_delay_ms / static_cast<double>(n),
                                 std::memory_order_relaxed);
        }
    }

    // Write CSV row
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file.is_open()) {
        m_file << seq_num      << ","
               << send_time_us << ","
               << recv_time_us << ","
               << std::fixed << std::setprecision(3) << delay_ms << ","
               << (dropped ? 1 : 0) << "\n";
    }
}

void Logger::printSummary() const {
    uint64_t total   = m_total.load();
    uint64_t dropped = m_dropped.load();

    if (total == 0) {
        std::cout << "[Logger] No packets logged.\n";
        return;
    }

    double avg  = avgDelayMs();
    double maxd = m_max_delay_ms.load(std::memory_order_relaxed);
    double loss = lossPercent();

    std::cout << "\n=== Session Summary ===\n"
              << "  Total packets : " << total   << "\n"
              << "  Dropped       : " << dropped << "\n"
              << "  Packet loss   : " << std::fixed << std::setprecision(2)
              << loss << " %\n"
              << "  Avg delay     : " << avg  << " ms\n"
              << "  Max delay     : " << maxd << " ms\n"
              << "======================\n";
}

double Logger::avgDelayMs() const {
    return m_avg_delay_ms.load(std::memory_order_relaxed);
}

double Logger::lossPercent() const {
    uint64_t total = m_total.load(std::memory_order_relaxed);
    if (total == 0) return 0.0;
    return 100.0 * static_cast<double>(m_dropped.load(std::memory_order_relaxed))
           / static_cast<double>(total);
}
