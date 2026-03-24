#include "Packet.h"
#include <cstring>
#include <cassert>

std::vector<uint8_t> AudioPacket::serialize() const {
    size_t payload_bytes = header.payload_size;
    std::vector<uint8_t> buf(PACKET_HEADER_SIZE + payload_bytes);

    // Copy packed header into buffer
    std::memcpy(buf.data(), &header, PACKET_HEADER_SIZE);

    // Copy int16_t samples as raw bytes
    if (!samples.empty()) {
        std::memcpy(buf.data() + PACKET_HEADER_SIZE,
                    samples.data(),
                    payload_bytes);
    }

    return buf;
}

bool AudioPacket::deserialize(const uint8_t* data, size_t size, AudioPacket& out) {
    // Must have at least a full header
    if (size < PACKET_HEADER_SIZE) return false;

    std::memcpy(&out.header, data, PACKET_HEADER_SIZE);

    const size_t payload_bytes = out.header.payload_size;

    // Guard against corrupt/truncated packets
    if (size < PACKET_HEADER_SIZE + payload_bytes) return false;
    if (payload_bytes == 0)                         return true;  // empty frame OK
    if (payload_bytes % sizeof(int16_t) != 0)       return false; // must be even

    const size_t num_samples = payload_bytes / sizeof(int16_t);
    out.samples.resize(num_samples);
    std::memcpy(out.samples.data(),
                data + PACKET_HEADER_SIZE,
                payload_bytes);

    return true;
}
