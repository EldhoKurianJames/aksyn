#include "udp_sender.h"
#include <iostream>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

UdpSender::UdpSender() {
    // Initialise Winsock (safe to call multiple times per process)
    WSADATA wd{};
    int rc = WSAStartup(MAKEWORD(2, 2), &wd);
    if (rc != 0) {
        std::cerr << "[UdpSender] WSAStartup failed: " << rc << "\n";
    }
}

UdpSender::~UdpSender() {
    close();
    WSACleanup();
}

bool UdpSender::open(const std::string& host, uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        std::cerr << "[UdpSender] socket() failed: " << WSAGetLastError() << "\n";
        return false;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port   = htons(port);

    if (inet_pton(AF_INET, host.c_str(), &dest.sin_addr) != 1) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family   = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
            std::cerr << "[UdpSender] Cannot resolve host: " << host << "\n";
            closesocket(s);
            return false;
        }
        dest.sin_addr = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr;
        freeaddrinfo(res);
    }

    if (connect(s, reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) == SOCKET_ERROR) {
        std::cerr << "[UdpSender] connect() failed: " << WSAGetLastError() << "\n";
        closesocket(s);
        return false;
    }

    m_sock = static_cast<uintptr_t>(s);
    m_open = true;
    std::cout << "[UdpSender] Sending to " << host << ":" << port << "\n";
    return true;
}

void UdpSender::close() {
    if (m_open) {
        closesocket(static_cast<SOCKET>(m_sock));
        m_open = false;
        m_sock = static_cast<uintptr_t>(~0);
    }
}

bool UdpSender::send(const AudioPacket& packet) {
    if (!m_open) return false;

    auto buf = packet.serialize();

    int sent = ::send(static_cast<SOCKET>(m_sock),
                      reinterpret_cast<const char*>(buf.data()),
                      static_cast<int>(buf.size()),
                      0);

    if (sent == SOCKET_ERROR) {
        std::cerr << "[UdpSender] send() error: " << WSAGetLastError() << "\n";
        return false;
    }

    m_packets_sent.fetch_add(1, std::memory_order_relaxed);
    return true;
}
