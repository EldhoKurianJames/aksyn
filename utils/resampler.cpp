#include "resampler.h"
#include <cmath>
#include <algorithm>

Resampler::Resampler(uint32_t input_rate, uint32_t output_rate, int channels)
    : m_input_rate(input_rate)
    , m_output_rate(output_rate)
    , m_channels(channels)
    , m_ratio(static_cast<double>(output_rate) / static_cast<double>(input_rate))
    , m_phase(0.0)
{}

std::vector<int16_t> Resampler::process(const int16_t* input, size_t input_frames) {
    if (isPassthrough()) {
        // No conversion needed – direct copy
        return std::vector<int16_t>(input,
                                    input + input_frames * static_cast<size_t>(m_channels));
    }

    // Estimate output frame count (+2 guard to avoid off-by-one on last block)
    size_t est_out = static_cast<size_t>(
        std::ceil(static_cast<double>(input_frames) * m_ratio)) + 2;

    std::vector<int16_t> output;
    output.reserve(est_out * static_cast<size_t>(m_channels));

    double pos = m_phase; // fractional position in current input block

    while (true) {
        size_t idx0 = static_cast<size_t>(pos);
        if (idx0 + 1 >= input_frames) break; // need two adjacent frames to interpolate

        size_t idx1 = idx0 + 1;
        double frac = pos - static_cast<double>(idx0);

        for (int ch = 0; ch < m_channels; ++ch) {
            double s0 = static_cast<double>(input[idx0 * m_channels + ch]);
            double s1 = static_cast<double>(input[idx1 * m_channels + ch]);
            // Linear interpolation between adjacent samples
            double s  = s0 + frac * (s1 - s0);
            output.push_back(static_cast<int16_t>(
                std::clamp(s, -32768.0, 32767.0)));
        }

        pos += 1.0 / m_ratio; // advance by one output step in input-frame units
    }

    // Carry phase remainder into next block
    // Wrap so it is relative to the start of the next input block
    m_phase = pos - static_cast<double>(
        static_cast<size_t>(pos / static_cast<double>(input_frames))
        * input_frames);

    return output;
}
