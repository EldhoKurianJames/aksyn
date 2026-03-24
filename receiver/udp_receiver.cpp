#include "udp_receiver.h"
#include "../utils/time_utils.h"
#include <iostream>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

UdpReceiver::UdpReceiver() {
    WSADATA wd{};
    int rc = WSAStartup(MAKEWORD(2, 2), &wd);
    if (rc != 0) {
        std::cerr << "[UdpReceiver] WSAStartup failed: " << rc << "\n";
    }
}

UdpReceiver::~UdpReceiver() {
    stop();
    WSACleanup();
}

bool UdpReceiver::start(uint16_t port,
                        JitterBuffer&  buffer,
                        Logger&        logger,
                        PacketCallback on_pkt) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        std::cerr << "[UdpReceiver] socket() failed: " << WSAGetLastError() << "\n";
        return false;
    }

    // Enable address reuse so we can restart quickly
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    // Set receive timeout so the loop can check g_running regularly
    DWORD timeout_ms = 200;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "[UdpReceiver] bind() failed: " << WSAGetLastError() << "\n";
        closesocket(s);
        return false;
    }

    m_sock = static_cast<uintptr_t>(s);
    m_running.store(true);
    std::cout << "[UdpReceiver] Listening on port " << port << "\n";

    m_thread = std::thread(&UdpReceiver::receiverLoop, this,
                           port, &buffer, &logger, std::move(on_pkt));
    return true;
}

void UdpReceiver::stop() {
    m_running.store(false);
    if (m_sock != static_cast<uintptr_t>(~0)) {
        closesocket(static_cast<SOCKET>(m_sock));
        m_sock = static_cast<uintptr_t>(~0);
    }
    if (m_thread.joinable()) m_thread.join();
}

void UdpReceiver::receiverLoop(uint16_t /*port*/,
                                JitterBuffer*  buffer,
                                Logger*        logger,
                                PacketCallback on_pkt) {
    static constexpr int BUF_SIZE = MAX_PACKET_SIZE + 64;
    std::vector<uint8_t> raw(BUF_SIZE);

    while (m_running.load()) {
        int n = recv(static_cast<SOCKET>(m_sock),
                     reinterpret_cast<char*>(raw.data()),
                     BUF_SIZE,
                     0);

        if (n == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err == WSAETIMEDOUT || err == WSAEINTR) continue; // normal timeout
            if (!m_running.load()) break;
            std::cerr << "[UdpReceiver] recv() error: " << err << "\n";
            continue;
        }

        if (n < static_cast<int>(PACKET_HEADER_SIZE)) continue; // runt packet

        const uint64_t recv_time = getCurrentTimeMicros();

        AudioPacket pkt;
        if (!AudioPacket::deserialize(raw.data(), static_cast<size_t>(n), pkt)) {
            std::cerr << "[UdpReceiver] Deserialise failed (size=" << n << ").\n";
            continue;
        }

        m_received.fetch_add(1, std::memory_order_relaxed);

        // Compute one-way delay (requires sender and receiver clocks to be synced,
        // or to be on the same machine in loopback testing)
        const double delay_ms = computeDelayMs(pkt.header.timestamp, recv_time);

        // Push into jitter buffer; it will drop if delay > MAX_DELAY_MS
        bool accepted = buffer->push(pkt, delay_ms);
        if (!accepted) {
            m_dropped.fetch_add(1, std::memory_order_relaxed);
        }

        // Log this packet
        logger->logPacket(pkt.header.sequence_number,
                          pkt.header.timestamp,
                          recv_time,
                          delay_ms,
                          !accepted);

        // Optional extra callback
        if (on_pkt) on_pkt(pkt, delay_ms);
    }

    std::cout << "[UdpReceiver] Receiver thread exited.\n";
}
