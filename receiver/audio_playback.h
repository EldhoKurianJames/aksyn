#pragma once
#include "jitter_buffer.h"
#include <atomic>
#include <string>
#include <portaudio.h>

// Manages audio output via PortAudio.
// The PortAudio callback pulls frames from the JitterBuffer in real time.
class AudioPlayback {
public:
    AudioPlayback(uint32_t sample_rate, int channels, int frames_per_buffer);
    ~AudioPlayback();
    bool start(JitterBuffer& buffer);
    void stop();

    bool     isRunning()   const { return m_running.load(); }
    std::string deviceName() const { return m_device_name; }

private:
    static int paCallback(const void*                     inputBuffer,
                          void*                           outputBuffer,
                          unsigned long                   framesPerBuffer,
                          const PaStreamCallbackTimeInfo* timeInfo,
                          PaStreamCallbackFlags           statusFlags,
                          void*                           userData);

    PaStream*         m_stream    = nullptr;
    uint32_t          m_sample_rate;
    int               m_channels;
    int               m_frames_per_buf;
    std::string       m_device_name;
    std::atomic<bool> m_running{false};

    JitterBuffer*     m_buffer = nullptr;
};
