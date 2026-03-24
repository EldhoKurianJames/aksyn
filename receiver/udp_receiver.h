#pragma once
#include "jitter_buffer.h"
#include "../common/Logger.h"
#include <string>
#include <thread>
#include <atomic>
#include <cstdint>
#include <functional>

// Callback fired for each successfully deserialised packet.
// Receives: packet, delay_ms
using PacketCallback = std::function<void(const AudioPacket&, double delay_ms)>;
class UdpReceiver {
public:
    UdpReceiver();
    ~UdpReceiver();
    bool start(uint16_t port,
               JitterBuffer&  buffer,
               Logger&        logger,
               PacketCallback on_pkt = nullptr);

    void stop();

    bool     isRunning()      const { return m_running.load(); }
    uint64_t packetsReceived() const { return m_received.load(); }
    uint64_t packetsDropped()  const { return m_dropped.load(); }

private:
    void receiverLoop(uint16_t port,
                      JitterBuffer* buffer,
                      Logger*       logger,
                      PacketCallback on_pkt);

    std::thread            m_thread;
    std::atomic<bool>      m_running{false};
    std::atomic<uint64_t>  m_received{0};
    std::atomic<uint64_t>  m_dropped{0};

    // Socket handle stored as uintptr_t to avoid pulling in winsock headers here
    uintptr_t m_sock = static_cast<uintptr_t>(~0);
};
