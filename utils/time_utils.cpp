#include "time_utils.h"
#include <chrono>

uint64_t getCurrentTimeMicros() {
    using namespace std::chrono;
    // high_resolution_clock gives the finest tick period available on the platform
    auto tp = high_resolution_clock::now().time_since_epoch();
    return static_cast<uint64_t>(duration_cast<microseconds>(tp).count());
}
