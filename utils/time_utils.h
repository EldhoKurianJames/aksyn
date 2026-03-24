#pragma once
#include <cstdint>

// Returns current wall-clock time in microseconds (high resolution).
// Uses std::chrono::high_resolution_clock – suitable for LAN delay measurement.
uint64_t getCurrentTimeMicros();

// Convert microseconds to milliseconds (as floating point).
inline double microsToMillis(uint64_t us) {
    return static_cast<double>(us) / 1000.0;
}

// Compute one-way delay. Guards against negative values from minor clock skew.
inline double computeDelayMs(uint64_t send_us, uint64_t recv_us) {
    if (recv_us <= send_us) return 0.0;
    return microsToMillis(recv_us - send_us);
}
