#pragma once
#include <functional>
#include <vector>
#include <cstdint>
#include <string>
#include <atomic>
#include <portaudio.h>

// Called from the PortAudio callback with each captured frame.
// 'samples' : PCM int16 samples (mono), 'count' : number of frames,
// 'sample_rate' : actual rate after resampling to target.
using CaptureCallback = std::function<void(const int16_t* samples,
                                           size_t         count,
                                           uint32_t       sample_rate)>;

// Manages microphone capture via PortAudio.
// Automatically resamples to target_sample_rate when the device
// does not natively support that rate.
class AudioCapture {
public:
    AudioCapture(uint32_t target_sample_rate, int channels, int frames_per_buffer);
    ~AudioCapture();

    // Open the default input device and start the audio callback.
    // Returns false on failure.
    bool start(CaptureCallback callback);

    // Stop the stream and release PortAudio resources.
    void stop();

    bool     isRunning()     const { return m_running.load(); }
    uint32_t deviceRate()    const { return m_device_rate; }
    std::string deviceName() const { return m_device_name; }

private:
    // PortAudio callback – runs in a dedicated real-time thread
    static int paCallback(const void*                     inputBuffer,
                          void*                           outputBuffer,
                          unsigned long                   framesPerBuffer,
                          const PaStreamCallbackTimeInfo* timeInfo,
                          PaStreamCallbackFlags           statusFlags,
                          void*                           userData);

    PaStream*       m_stream    = nullptr;
    uint32_t        m_target_rate;
    uint32_t        m_device_rate = 0;
    int             m_channels;
    int             m_frames_per_buf;
    std::string     m_device_name;
    std::atomic<bool> m_running{false};

    // Per-stream callback state (heap-allocated, owned by this class)
    struct CallbackData;
    CallbackData* m_cb_data = nullptr;
};
