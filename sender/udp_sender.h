#pragma once
#include "../common/Packet.h"
#include <string>
#include <atomic>
#include <cstdint>


class UdpSender {
public:
    UdpSender();
    ~UdpSender();

    // Resolve 'host' (IP or hostname) and bind to the remote endpoint.
    // Returns false if the socket cannot be created or the address is invalid.
    bool open(const std::string& host, uint16_t port);
    void close();
    bool send(const AudioPacket& packet);

    uint64_t packetsSent() const { return m_packets_sent.load(); }

private:
    uintptr_t         m_sock = static_cast<uintptr_t>(~0); // INVALID_SOCKET
    std::atomic<uint64_t> m_packets_sent{0};
    bool              m_open = false;
};
