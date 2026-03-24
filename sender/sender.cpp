
#include <iostream>
#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <condition_variable>
#include <csignal>
#include <string>
#include <chrono>
#include <sstream>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../common/Packet.h"
#include "../utils/time_utils.h"
#include "audio_capture.h"
#include "udp_sender.h"

// --------------- Global flags -------------------------
static std::atomic<bool> g_running{true};
static std::atomic<bool> g_streaming{false}; // controlled by HTTP
static void signalHandler(int) { g_running.store(false); }

struct FrameQueue {
    static constexpr size_t MAX_FRAMES = 64; // ~320ms buffer for sustained audio

    void push(std::vector<int16_t> frame) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_q.size() >= MAX_FRAMES) {
            m_q.pop(); // drop oldest – real-time behaviour, no stale audio
            m_dropped_frames.fetch_add(1, std::memory_order_relaxed);
        }
        m_q.push(std::move(frame));
        m_cv.notify_one();
    }

    uint64_t droppedFrames() const {
        return m_dropped_frames.load(std::memory_order_relaxed);
    }

    bool pop(std::vector<int16_t>& out, int timeout_ms = 50) {
        std::unique_lock<std::mutex> lk(m_mtx);
        bool ok = m_cv.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                                [this] { return !m_q.empty() || !g_running.load(); });
        if (!ok || m_q.empty()) return false;
        out = std::move(m_q.front());
        m_q.pop();
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        while (!m_q.empty()) m_q.pop();
    }

    bool empty() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_q.empty();
    }

private:
    mutable std::mutex             m_mtx;
    std::condition_variable        m_cv;
    std::queue<std::vector<int16_t>> m_q;
    std::atomic<uint64_t>          m_dropped_frames{0};
};

// --------------- HTTP Control Server ----------------------
static void httpControlThread(uint16_t http_port) {
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) return;

    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    DWORD tv = 500;
    setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&tv), sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(http_port);
    addr.sin_addr.s_addr = INADDR_ANY;
    bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    listen(srv, 8);

    std::cout << "[HTTP] Control server at http://localhost:" << http_port << "\n";

    while (g_running.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(srv, &fds);
        timeval timeout{0, 200000};
        int sel = select(0, &fds, nullptr, nullptr, &timeout);
        if (sel <= 0) continue;

        SOCKET client = accept(srv, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;

        DWORD ctv = 1000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&ctv), sizeof(ctv));

        char req_buf[2048] = {};
        recv(client, req_buf, sizeof(req_buf) - 1, 0);

        std::string req(req_buf);
        std::string method, path;
        {
            std::istringstream ss(req);
            ss >> method >> path;
        }

        std::string response;
        if (path == "/start") {
            g_streaming.store(true);
            response = "HTTP/1.0 200 OK\r\nAccess-Control-Allow-Origin: *\r\n"
                      "Content-Type: application/json\r\nConnection: close\r\n\r\n"
                      "{\"status\":\"started\"}";
        } else if (path == "/stop") {
            g_streaming.store(false);
            response = "HTTP/1.0 200 OK\r\nAccess-Control-Allow-Origin: *\r\n"
                      "Content-Type: application/json\r\nConnection: close\r\n\r\n"
                      "{\"status\":\"stopped\"}";
        } else if (path == "/status") {
            std::ostringstream json;
            json << "{\"streaming\":" << (g_streaming.load() ? "true" : "false") << "}";
            response = "HTTP/1.0 200 OK\r\nAccess-Control-Allow-Origin: *\r\n"
                      "Content-Type: application/json\r\nConnection: close\r\n\r\n" + json.str();
        } else if (method == "OPTIONS") {
            response = "HTTP/1.0 204 No Content\r\n"
                      "Access-Control-Allow-Origin: *\r\n"
                      "Access-Control-Allow-Methods: GET,POST\r\n"
                      "Connection: close\r\n\r\n";
        } else {
            response = "HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n";
        }

        ::send(client, response.c_str(), static_cast<int>(response.size()), 0);
        closesocket(client);
    }

    closesocket(srv);
    std::cout << "[HTTP] Control server stopped.\n";
}

// --------------- Main -----------------------------------------
int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cout << "Usage: sender <receiver_ip> <receiver_port>\n"
                  << "Example: sender.exe 192.168.1.100 9000\n";
        return 1;
    }

    const std::string receiver_ip  = argv[1];
    const uint16_t    receiver_port = static_cast<uint16_t>(std::stoi(argv[2]));
    const uint16_t    http_port = 8081; // Control server port

    // Initialize Winsock for HTTP server
    WSADATA wd{};
    WSAStartup(MAKEWORD(2, 2), &wd);

    // Register Ctrl+C handler for graceful shutdown
    std::signal(SIGINT,  signalHandler);
    std::signal(SIGTERM, signalHandler);

    std::cout << "=== AKSYN Audio Sender ===\n"
              << "Target     : " << receiver_ip << ":" << receiver_port << "\n"
              << "HTTP Control: http://localhost:" << http_port << "\n"
              << "Sample rate: " << TARGET_SAMPLE_RATE << " Hz\n"
              << "Channels   : " << CHANNELS << "\n"
              << "Frame size : " << FRAMES_PER_PACKET << " samples (~5 ms)\n"
              << "Use frontend to start/stop or press Ctrl+C to exit.\n\n";

    // ----- Setup UDP socket -----
    UdpSender udp;
    if (!udp.open(receiver_ip, receiver_port)) {
        std::cerr << "[Sender] Failed to open UDP socket. Exiting.\n";
        return 1;
    }

    // ----- Setup audio capture -----
    // Use much larger PortAudio buffer (16x FRAMES_PER_PACKET = ~80ms) to prevent capture gaps
    AudioCapture capture(TARGET_SAMPLE_RATE, CHANNELS, FRAMES_PER_PACKET * 16);

    FrameQueue frame_queue;

    std::vector<int16_t> accumulator;
    accumulator.reserve(FRAMES_PER_PACKET * 16);
    std::mutex acc_mtx;

    auto captureCallback = [&](const int16_t* samples, size_t count, uint32_t /*rate*/) {
        std::lock_guard<std::mutex> lk(acc_mtx);
        accumulator.insert(accumulator.end(), samples, samples + count);

        // Slice off complete FRAMES_PER_PACKET chunks and enqueue
        while (accumulator.size() >= static_cast<size_t>(FRAMES_PER_PACKET)) {
            std::vector<int16_t> frame(
                accumulator.begin(),
                accumulator.begin() + FRAMES_PER_PACKET);
            accumulator.erase(accumulator.begin(),
                              accumulator.begin() + FRAMES_PER_PACKET);
            frame_queue.push(std::move(frame));
        }
    };

    if (!capture.start(captureCallback)) {
        std::cerr << "[Sender] Failed to start audio capture. Exiting.\n";
        return 1;
    }

    // Initially paused - wait for HTTP /start command
    capture.stop();
    std::cout << "[Sender] Ready. Waiting for start command from frontend...\n";

    // ----- HTTP control server thread -----
    std::thread http_thread(httpControlThread, http_port);

    // ----- UDP sender thread -----
    uint16_t seq_num = 0;
    bool was_streaming = false;

    std::thread sender_thread([&]() {
        std::vector<int16_t> frame;
        while (g_running.load() || !frame_queue.empty()) {
            bool is_streaming = g_streaming.load();
            
            // Handle state transitions
            if (is_streaming && !was_streaming) {
                std::cout << "[Sender] Starting streaming...\n";
                capture.start(captureCallback);
                was_streaming = true;
            } else if (!is_streaming && was_streaming) {
                std::cout << "[Sender] Stopping streaming...\n";
                capture.stop();
                frame_queue.clear();
                was_streaming = false;
            }

            if (!is_streaming) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }

            if (!frame_queue.pop(frame)) continue;

            AudioPacket pkt{};
            pkt.header.sequence_number = seq_num++;
            pkt.header.timestamp       = getCurrentTimeMicros();
            pkt.header.sample_rate     = TARGET_SAMPLE_RATE;
            pkt.header.channels        = static_cast<uint8_t>(CHANNELS);
            pkt.header.payload_size    = static_cast<uint16_t>(
                frame.size() * sizeof(int16_t));
            pkt.samples                = std::move(frame);

            udp.send(pkt);
        }
    });

    // ----- Periodic stats print -----
    std::thread stats_thread([&]() {
        while (g_running.load()) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            if (g_running.load()) {
                std::cout << "[Sender] Packets sent: " << udp.packetsSent()
                          << "  (seq=" << seq_num << ")"
                          << "  dropped_frames=" << frame_queue.droppedFrames()
                          << "\n";
            }
        }
    });

    // ----- Block until Ctrl+C -----
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    std::cout << "\n[Sender] Shutting down...\n";
    g_streaming.store(false);
    capture.stop();
    sender_thread.join();
    stats_thread.join();
    http_thread.join();

    std::cout << "[Sender] Total packets sent: " << udp.packetsSent() << "\n";
    udp.close();
    WSACleanup();
    return 0;
}
