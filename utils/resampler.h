#pragma once
#include <vector>
#include <cstdint>

// Linear-interpolation resampler.
// Converts mono/stereo PCM from input_rate to output_rate.
// Phase is preserved across successive calls for gapless streaming.
class Resampler {
public:
    Resampler(uint32_t input_rate, uint32_t output_rate, int channels);

    // Resample 'input_frames' frames from 'input'.
    // Returns resampled frames as int16_t PCM.
    std::vector<int16_t> process(const int16_t* input, size_t input_frames);

    // True when no conversion is needed (rates are equal)
    bool isPassthrough() const { return m_input_rate == m_output_rate; }

    uint32_t inputRate()  const { return m_input_rate; }
    uint32_t outputRate() const { return m_output_rate; }

private:
    uint32_t m_input_rate;
    uint32_t m_output_rate;
    int      m_channels;
    double   m_ratio;  // output_rate / input_rate
    double   m_phase;  // fractional carry-over position between blocks
};
