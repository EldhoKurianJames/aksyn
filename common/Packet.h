#pragma once
#include <cstdint>
#include <vector>
#include <cstring>

// ---------------------------------------------------------------
// Packet layout (all fields in host byte order – LAN same-arch):
//   [seq_num: 2][timestamp: 8][sample_rate: 4][channels: 1]
//   [payload_size: 2][audio_data: payload_size bytes]
// Total header: 17 bytes
// ---------------------------------------------------------------

#pragma pack(push, 1)
struct PacketHeader {
    uint16_t sequence_number; // Monotonically increasing counter
    uint64_t timestamp;       // Microseconds since epoch at capture time
    uint32_t sample_rate;     // e.g. 44100
    uint8_t  channels;        // 1 = mono
    uint16_t payload_size;    // Byte count of the PCM payload
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 17, "PacketHeader must be 17 bytes");

constexpr size_t PACKET_HEADER_SIZE = sizeof(PacketHeader);
constexpr size_t MAX_AUDIO_PAYLOAD  = 2048; // bytes (~1000 samples @ 16-bit)
constexpr size_t MAX_PACKET_SIZE    = PACKET_HEADER_SIZE + MAX_AUDIO_PAYLOAD;

// Convenience constants for the audio configuration
constexpr uint32_t TARGET_SAMPLE_RATE = 44100;
constexpr int      CHANNELS           = 1;
constexpr int      FRAMES_PER_PACKET  = 220;  // 5 ms @ 44100 Hz

struct AudioPacket {
    PacketHeader         header;
    std::vector<int16_t> samples; // PCM 16-bit signed

    // Serialize to a flat byte buffer ready for UDP transmission
    std::vector<uint8_t> serialize() const;

    // Populate this packet from raw received bytes; returns false on error
    static bool deserialize(const uint8_t* data, size_t size, AudioPacket& out);
};
