#include "audio_capture.h"
#include "../utils/resampler.h"
#include <iostream>
#include <stdexcept>
#include <cstring>

// Internal state passed to the PortAudio callback
struct AudioCapture::CallbackData {
    CaptureCallback callback;
    uint32_t        device_rate;
    uint32_t        target_rate;
    int             channels;
    Resampler*      resampler;
};

AudioCapture::AudioCapture(uint32_t target_sample_rate,
                           int      channels,
                           int      frames_per_buffer)
    : m_target_rate(target_sample_rate)
    , m_channels(channels)
    , m_frames_per_buf(frames_per_buffer)
{
    PaError err = Pa_Initialize();
    if (err != paNoError) {
        throw std::runtime_error(
            std::string("[Capture] Pa_Initialize failed: ") + Pa_GetErrorText(err));
    }
}

AudioCapture::~AudioCapture() {
    stop();
    Pa_Terminate();
}

bool AudioCapture::start(CaptureCallback callback) {
    PaDeviceIndex devIdx = Pa_GetDefaultInputDevice();
    if (devIdx == paNoDevice) {
        std::cerr << "[Capture] No default input device found.\n";
        return false;
    }

    const PaDeviceInfo* di = Pa_GetDeviceInfo(devIdx);
    m_device_name = di ? di->name : "Unknown";
    m_device_rate = di ? static_cast<uint32_t>(di->defaultSampleRate) : m_target_rate;

    std::cout << "[Capture] Device: \"" << m_device_name
              << "\"  native rate: " << m_device_rate << " Hz\n";

    // Check if the device supports the target rate directly
    PaStreamParameters ip{};
    ip.device                    = devIdx;
    ip.channelCount              = m_channels;
    ip.sampleFormat              = paInt16;
    ip.suggestedLatency          = di ? di->defaultLowInputLatency : 0.02;
    ip.hostApiSpecificStreamInfo = nullptr;

    double open_rate = m_target_rate;
    if (Pa_IsFormatSupported(&ip, nullptr, open_rate) != paFormatIsSupported) {
        open_rate = m_device_rate;
        std::cout << "[Capture] Target rate " << m_target_rate
                  << " Hz not supported; opening at " << open_rate
                  << " Hz and resampling.\n";
    }

    m_cb_data              = new CallbackData{};
    m_cb_data->callback    = std::move(callback);
    m_cb_data->device_rate = static_cast<uint32_t>(open_rate);
    m_cb_data->target_rate = m_target_rate;
    m_cb_data->channels    = m_channels;
    m_cb_data->resampler   = new Resampler(m_cb_data->device_rate,
                                           m_target_rate,
                                           m_channels);

    PaError err = Pa_OpenStream(
        &m_stream,
        &ip,
        nullptr,         // no output
        open_rate,
        static_cast<unsigned long>(m_frames_per_buf),
        paClipOff,       // disable built-in clipping (we do it ourselves)
        paCallback,
        m_cb_data
    );

    if (err != paNoError) {
        std::cerr << "[Capture] Pa_OpenStream failed: " << Pa_GetErrorText(err) << "\n";
        delete m_cb_data->resampler;
        delete m_cb_data;
        m_cb_data = nullptr;
        return false;
    }

    err = Pa_StartStream(m_stream);
    if (err != paNoError) {
        std::cerr << "[Capture] Pa_StartStream failed: " << Pa_GetErrorText(err) << "\n";
        Pa_CloseStream(m_stream);
        m_stream = nullptr;
        delete m_cb_data->resampler;
        delete m_cb_data;
        m_cb_data = nullptr;
        return false;
    }

    m_running.store(true);
    std::cout << "[Capture] Streaming at " << open_rate << " Hz "
              << "(target " << m_target_rate << " Hz).\n";
    return true;
}

void AudioCapture::stop() {
    if (m_stream) {
        Pa_StopStream(m_stream);
        Pa_CloseStream(m_stream);
        m_stream = nullptr;
    }
    m_running.store(false);

    if (m_cb_data) {
        delete m_cb_data->resampler;
        delete m_cb_data;
        m_cb_data = nullptr;
    }
}

int AudioCapture::paCallback(const void*                     inputBuffer,
                              void*                           /*outputBuffer*/,
                              unsigned long                   framesPerBuffer,
                              const PaStreamCallbackTimeInfo* /*timeInfo*/,
                              PaStreamCallbackFlags           /*statusFlags*/,
                              void*                           userData) {
    auto* cd = static_cast<CallbackData*>(userData);
    const auto* in = static_cast<const int16_t*>(inputBuffer);

    if (!in) return paContinue; // underrun guard

    if (cd->resampler->isPassthrough()) {
        // No conversion needed
        cd->callback(in, framesPerBuffer, cd->target_rate);
    } else {
        // Resample from device rate to target rate
        auto resampled = cd->resampler->process(in, framesPerBuffer);
        if (!resampled.empty()) {
            size_t out_frames = resampled.size() / static_cast<size_t>(cd->channels);
            cd->callback(resampled.data(), out_frames, cd->target_rate);
        }
    }

    return paContinue;
}
