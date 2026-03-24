#include "audio_playback.h"
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <algorithm>

AudioPlayback::AudioPlayback(uint32_t sample_rate, int channels, int frames_per_buffer)
    : m_sample_rate(sample_rate)
    , m_channels(channels)
    , m_frames_per_buf(frames_per_buffer)
{
    PaError err = Pa_Initialize();
    if (err != paNoError) {
        throw std::runtime_error(
            std::string("[Playback] Pa_Initialize failed: ") + Pa_GetErrorText(err));
    }
}

AudioPlayback::~AudioPlayback() {
    stop();
    Pa_Terminate();
}

bool AudioPlayback::start(JitterBuffer& buffer) {
    m_buffer = &buffer;

    PaDeviceIndex devIdx = Pa_GetDefaultOutputDevice();
    if (devIdx == paNoDevice) {
        std::cerr << "[Playback] No default output device found.\n";
        return false;
    }

    const PaDeviceInfo* di = Pa_GetDeviceInfo(devIdx);
    m_device_name = di ? di->name : "Unknown";
    std::cout << "[Playback] Device: \"" << m_device_name << "\"\n";

    PaStreamParameters op{};
    op.device                    = devIdx;
    op.channelCount              = m_channels;
    op.sampleFormat              = paInt16;
    op.suggestedLatency          = di ? di->defaultLowOutputLatency : 0.02;
    op.hostApiSpecificStreamInfo = nullptr;

    PaError err = Pa_OpenStream(
        &m_stream,
        nullptr,         // no input
        &op,
        static_cast<double>(m_sample_rate),
        static_cast<unsigned long>(m_frames_per_buf),
        paClipOff,
        paCallback,
        this             // pass 'this' so callback can access m_buffer
    );

    if (err != paNoError) {
        std::cerr << "[Playback] Pa_OpenStream failed: " << Pa_GetErrorText(err) << "\n";
        return false;
    }

    err = Pa_StartStream(m_stream);
    if (err != paNoError) {
        std::cerr << "[Playback] Pa_StartStream failed: " << Pa_GetErrorText(err) << "\n";
        Pa_CloseStream(m_stream);
        m_stream = nullptr;
        return false;
    }

    m_running.store(true);
    std::cout << "[Playback] Streaming started at " << m_sample_rate << " Hz.\n";
    return true;
}

void AudioPlayback::stop() {
    if (m_stream) {
        Pa_StopStream(m_stream);
        Pa_CloseStream(m_stream);
        m_stream  = nullptr;
        m_buffer  = nullptr;
    }
    m_running.store(false);
}

int AudioPlayback::paCallback(const void* /*inputBuffer*/,
                               void*       outputBuffer,
                               unsigned long framesPerBuffer,
                               const PaStreamCallbackTimeInfo* /*timeInfo*/,
                               PaStreamCallbackFlags /*statusFlags*/,
                               void* userData) {
    auto* self = static_cast<AudioPlayback*>(userData);
    auto* out  = static_cast<int16_t*>(outputBuffer);

    if (!self->m_buffer) {
        // Safety: fill with silence if buffer not set
        std::memset(out, 0, framesPerBuffer * sizeof(int16_t));
        return paContinue;
    }

    // Pop one frame from the jitter buffer (returns silence if not ready/missing)
    auto frame = self->m_buffer->pop();

    // Copy to output (frame is always FRAMES_PER_PACKET samples)
    size_t to_copy = std::min(frame.size(), static_cast<size_t>(framesPerBuffer));
    std::memcpy(out, frame.data(), to_copy * sizeof(int16_t));

    // Zero-pad if output buffer is larger than our frame
    if (to_copy < framesPerBuffer) {
        std::memset(out + to_copy, 0,
                    (framesPerBuffer - to_copy) * sizeof(int16_t));
    }

    return paContinue;
}
