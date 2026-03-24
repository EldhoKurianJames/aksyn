
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <atomic>
#include <csignal>
#include <cstring>
#include <chrono>
#include <vector>
#include <iomanip>

#include "jitter_buffer.h"
#include "audio_playback.h"
#include "udp_receiver.h"
#include "../common/Logger.h"
#include "../common/Packet.h"

// --------------- Global shutdown flag -------------------------
static std::atomic<bool> g_running{true};
static void signalHandler(int) { g_running.store(false); }

// ==============================================================
// Minimal WAV file writer
// Writes a 44-byte header then streams raw PCM int16 samples.
// Call finalize() (or let the destructor do it) to patch the
// data/RIFF sizes in the header.
// ==============================================================
class WavWriter {
public:
    WavWriter(const std::string& path, uint32_t sr, uint16_t ch)
        : m_sample_rate(sr), m_channels(ch) {
        m_file.open(path, std::ios::binary);
        if (!m_file.is_open()) {
            std::cerr << "[WAV] Cannot open " << path << "\n";
            return;
        }
        writeHeader(0); // placeholder sizes
        std::cout << "[WAV] Writing to " << path << "\n";
    }

    ~WavWriter() { finalize(); }

    void write(const int16_t* samples, size_t count) {
        if (!m_file.is_open()) return;
        m_file.write(reinterpret_cast<const char*>(samples),
                     static_cast<std::streamsize>(count * sizeof(int16_t)));
        m_data_bytes += static_cast<uint32_t>(count * sizeof(int16_t));
    }

    void finalize() {
        if (!m_file.is_open() || m_finalized) return;
        m_finalized = true;
        // Patch sizes: go back and rewrite the header with actual byte counts
        m_file.seekp(0, std::ios::beg);
        writeHeader(m_data_bytes);
        m_file.close();
        std::cout << "[WAV] Saved " << m_data_bytes << " bytes of PCM.\n";
    }

private:
    void writeU32LE(uint32_t v) {
        m_file.write(reinterpret_cast<const char*>(&v), 4);
    }
    void writeU16LE(uint16_t v) {
        m_file.write(reinterpret_cast<const char*>(&v), 2);
    }
    void writeTag(const char* tag) { m_file.write(tag, 4); }

    void writeHeader(uint32_t data_bytes) {
        uint32_t byte_rate   = m_sample_rate * m_channels * 2; // 16-bit
        uint16_t block_align = static_cast<uint16_t>(m_channels * 2);

        writeTag("RIFF");
        writeU32LE(36 + data_bytes);  // total file size - 8
        writeTag("WAVE");
        writeTag("fmt ");
        writeU32LE(16);               // fmt chunk size
        writeU16LE(1);                // PCM
        writeU16LE(m_channels);
        writeU32LE(m_sample_rate);
        writeU32LE(byte_rate);
        writeU16LE(block_align);
        writeU16LE(16);               // bits per sample
        writeTag("data");
        writeU32LE(data_bytes);
    }

    std::ofstream m_file;
    uint32_t      m_sample_rate;
    uint16_t      m_channels;
    uint32_t      m_data_bytes = 0;
    bool          m_finalized  = false;
};

// ==============================================================
// Minimal HTTP/1.0 server (single-threaded accept loop).
// Serves the frontend files and a /stats JSON endpoint.
// Runs in its own thread; honours g_running.
// ==============================================================
static std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return "";
    return std::string(std::istreambuf_iterator<char>(f),
                       std::istreambuf_iterator<char>());
}

static std::string buildStatsJson(const Logger&       logger,
                                  const JitterBuffer& jb,
                                  const UdpReceiver&  udp,
                                  bool                running) {
    std::ostringstream ss;
    ss << "{"
       << "\"packets_received\":"   << udp.packetsReceived()   << ","
       << "\"packets_dropped\":"    << udp.packetsDropped()     << ","
       << "\"packet_loss_pct\":"    << logger.lossPercent()     << ","
       << "\"avg_delay_ms\":"       << logger.avgDelayMs()      << ","
       << "\"max_delay_ms\":"       << logger.maxDelayMs()      << ","
       << "\"jitter_ms\":"          << jb.avgJitterMs()         << ","
       << "\"buffer_depth\":"       << jb.currentDepth()        << ","
       << "\"target_depth\":"       << jb.targetDepth()         << ","
       << "\"silence_frames\":"     << jb.silenceFrames()       << ","
       << "\"running\":"            << (running ? "true" : "false")
       << "}";
    return ss.str();
}

static void sendHttpResponse(SOCKET client,
                              int    status_code,
                              const std::string& content_type,
                              const std::string& body,
                              bool cors = false) {
    std::string status_text = (status_code == 200) ? "OK" : "Not Found";
    std::ostringstream hdr;
    hdr << "HTTP/1.0 " << status_code << " " << status_text << "\r\n"
        << "Content-Type: "   << content_type << "\r\n"
        << "Content-Length: " << body.size()  << "\r\n";
    if (cors) {
        hdr << "Access-Control-Allow-Origin: *\r\n";
    }
    hdr << "Connection: close\r\n\r\n";

    std::string response = hdr.str() + body;
    ::send(client, response.c_str(), static_cast<int>(response.size()), 0);
}

static void httpServerThread(uint16_t            http_port,
                              const std::string&  frontend_dir,
                              const Logger*       logger,
                              const JitterBuffer* jb,
                              const UdpReceiver*  udp) {
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) return;

    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    // Non-blocking accept timeout via select
    DWORD tv = 500; // ms
    setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&tv), sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(http_port);
    addr.sin_addr.s_addr = INADDR_ANY;
    bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    listen(srv, 8);

    std::cout << "[HTTP] Dashboard at http://localhost:" << http_port << "\n";

    while (g_running.load()) {
        // Use select to avoid blocking accept indefinitely
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(srv, &fds);
        timeval timeout{0, 200000}; // 200 ms
        int sel = select(0, &fds, nullptr, nullptr, &timeout);
        if (sel <= 0) continue;

        SOCKET client = accept(srv, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;

        // Set a short recv timeout for the client socket
        DWORD ctv = 1000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&ctv), sizeof(ctv));

        // Read HTTP request line (first 2048 bytes is enough)
        char req_buf[2048] = {};
        recv(client, req_buf, sizeof(req_buf) - 1, 0);

        std::string req(req_buf);
        // Parse first line: "GET /path HTTP/1.x"
        std::string method, path;
        {
            std::istringstream ss(req);
            ss >> method >> path;
        }

        // Handle OPTIONS pre-flight (CORS)
        if (method == "OPTIONS") {
            std::string hdr =
                "HTTP/1.0 204 No Content\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: GET,POST\r\n"
                "Access-Control-Allow-Headers: Content-Type\r\n"
                "Connection: close\r\n\r\n";
            ::send(client, hdr.c_str(), static_cast<int>(hdr.size()), 0);
            closesocket(client);
            continue;
        }

        // Route requests
        if (path == "/stats") {
            std::string json = buildStatsJson(*logger, *jb, *udp, g_running.load());
            sendHttpResponse(client, 200, "application/json", json, true);

        } else if (path == "/" || path == "/index.html") {
            std::string body = readFile(frontend_dir + "/index.html");
            if (body.empty()) body = "<h1>Frontend not found. Run from audio_stream/</h1>";
            sendHttpResponse(client, 200, "text/html", body);

        } else if (path == "/app.js") {
            std::string body = readFile(frontend_dir + "/app.js");
            sendHttpResponse(client, body.empty() ? 404 : 200,
                             "application/javascript", body);

        } else if (path == "/style.css") {
            std::string body = readFile(frontend_dir + "/style.css");
            sendHttpResponse(client, body.empty() ? 404 : 200,
                             "text/css", body);

        } else if (path == "/download") {
            // Create a snapshot copy of the WAV file with proper header
            // Read the current live WAV file
            std::ifstream live_wav("received_audio.wav", std::ios::binary);
            if (!live_wav.is_open()) {
                sendHttpResponse(client, 404, "text/plain", "No audio file available yet", true);
            } else {
                // Read all data (skip the incomplete header, read raw PCM)
                live_wav.seekg(44, std::ios::beg); // Skip WAV header
                std::vector<char> pcm_data((std::istreambuf_iterator<char>(live_wav)),
                                           std::istreambuf_iterator<char>());
                live_wav.close();
                
                if (pcm_data.empty()) {
                    sendHttpResponse(client, 404, "text/plain", "No audio data recorded yet", true);
                } else {
                    // Create a proper WAV file in memory
                    std::ostringstream wav_stream;
                    
                    // Write WAV header
                    uint32_t data_size = static_cast<uint32_t>(pcm_data.size());
                    uint32_t sample_rate = TARGET_SAMPLE_RATE;
                    uint16_t channels = CHANNELS;
                    uint32_t byte_rate = sample_rate * channels * 2;
                    uint16_t block_align = channels * 2;
                    
                    auto writeU32 = [&](uint32_t v) { wav_stream.write(reinterpret_cast<const char*>(&v), 4); };
                    auto writeU16 = [&](uint16_t v) { wav_stream.write(reinterpret_cast<const char*>(&v), 2); };
                    auto writeTag = [&](const char* tag) { wav_stream.write(tag, 4); };
                    
                    writeTag("RIFF");
                    writeU32(36 + data_size);
                    writeTag("WAVE");
                    writeTag("fmt ");
                    writeU32(16);
                    writeU16(1); // PCM
                    writeU16(channels);
                    writeU32(sample_rate);
                    writeU32(byte_rate);
                    writeU16(block_align);
                    writeU16(16); // bits per sample
                    writeTag("data");
                    writeU32(data_size);
                    
                    // Write PCM data
                    wav_stream.write(pcm_data.data(), pcm_data.size());
                    
                    std::string wav_body = wav_stream.str();
                    
                    std::ostringstream hdr;
                    hdr << "HTTP/1.0 200 OK\r\n"
                        << "Content-Type: audio/wav\r\n"
                        << "Content-Disposition: attachment; filename=\"received_audio.wav\"\r\n"
                        << "Content-Length: " << wav_body.size() << "\r\n"
                        << "Access-Control-Allow-Origin: *\r\n"
                        << "Connection: close\r\n\r\n";
                    std::string response = hdr.str() + wav_body;
                    ::send(client, response.c_str(), static_cast<int>(response.size()), 0);
                }
            }

        } else {
            sendHttpResponse(client, 404, "text/plain", "Not Found");
        }

        closesocket(client);
    }

    closesocket(srv);
    std::cout << "[HTTP] Server stopped.\n";
}

// ==============================================================
// main
// ==============================================================
int main(int argc, char* argv[]) {
    const uint16_t udp_port  = (argc >= 2) ? static_cast<uint16_t>(std::stoi(argv[1])) : 9000;
    const uint16_t http_port = 8080;

    std::signal(SIGINT,  signalHandler);
    std::signal(SIGTERM, signalHandler);

    // Determine frontend path relative to CWD
    const std::string frontend_dir = "frontend";

    std::cout << "=== AKSYN Audio Receiver ===\n"
              << "UDP port   : " << udp_port  << "\n"
              << "HTTP port  : " << http_port << "\n"
              << "Sample rate: " << TARGET_SAMPLE_RATE << " Hz\n"
              << "Press Ctrl+C to stop.\n\n";

    // ----- Core components -----
    Logger        logger("packet_log.csv");
    JitterBuffer  jitter_buf;
    AudioPlayback playback(TARGET_SAMPLE_RATE, CHANNELS, FRAMES_PER_PACKET);
    UdpReceiver   udp_recv;
    WavWriter     wav("received_audio.wav", TARGET_SAMPLE_RATE,
                      static_cast<uint16_t>(CHANNELS));

    // Hook WAV writer into the packet callback so every accepted frame is saved
    auto on_packet = [&](const AudioPacket& pkt, double /*delay_ms*/) {
        if (!pkt.samples.empty()) {
            wav.write(pkt.samples.data(), pkt.samples.size());
        }
    };

    // ----- Start UDP receiver -----
    if (!udp_recv.start(udp_port, jitter_buf, logger, on_packet)) {
        std::cerr << "[Receiver] Failed to start UDP receiver.\n";
        return 1;
    }

    // ----- Start audio playback -----
    if (!playback.start(jitter_buf)) {
        std::cerr << "[Receiver] Failed to start audio playback.\n";
        return 1;
    }

    // ----- Start HTTP server in background thread -----
    std::thread http_thread(httpServerThread, http_port,
                            frontend_dir,
                            &logger, &jitter_buf, &udp_recv);

    // ----- Periodic console stats -----
    std::thread stats_thread([&]() {
        while (g_running.load()) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            if (!g_running.load()) break;
            
            // Print same stats as frontend sees
            uint64_t recv = udp_recv.packetsReceived();
            uint64_t drop = udp_recv.packetsDropped();
            double loss_pct = logger.lossPercent();
            double avg_dly = logger.avgDelayMs();
            double max_dly = logger.maxDelayMs();
            double jitter = jitter_buf.avgJitterMs();
            int buf_depth = jitter_buf.currentDepth();
            int buf_target = jitter_buf.targetDepth();
            
            std::cout << "[Stats]"
                      << "  recv=" << recv
                      << "  drop=" << drop
                      << "  loss=" << std::fixed << std::setprecision(2) << loss_pct << "%"
                      << "  avgDly=" << std::fixed << std::setprecision(1) << avg_dly << "ms"
                      << "  maxDly=" << std::fixed << std::setprecision(1) << max_dly << "ms"
                      << "  jitter=" << std::fixed << std::setprecision(2) << jitter << "ms"
                      << "  buf=" << buf_depth << "/" << buf_target
                      << "\n";
        }
    });

    // ----- Block until Ctrl+C -----
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    std::cout << "\n[Receiver] Shutting down...\n";

    udp_recv.stop();
    playback.stop();
    wav.finalize();
    logger.printSummary();

    http_thread.join();
    stats_thread.join();

    return 0;
}
