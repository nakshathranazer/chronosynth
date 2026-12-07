#ifndef CHRONOSYNTH_RUNTIME_PROTOCOL_H
#define CHRONOSYNTH_RUNTIME_PROTOCOL_H

#include <cstdint>
#include <string>
#include <vector>

namespace chronosynth::runtime {

constexpr uint8_t kProtocolVersion = 1;
constexpr std::size_t kMaxPayloadSize = 1024;

enum class MessageType : uint8_t {
    COMMAND = 1,
    ACK     = 2,
    ERROR   = 3
};

struct Packet {
    MessageType type = MessageType::COMMAND;
    uint32_t sequence = 0;
    std::vector<uint8_t> payload;
};

enum class DecodeStatus {
    OK,
    TOO_SHORT,
    BAD_MAGIC,
    BAD_VERSION,
    BAD_TYPE,
    PAYLOAD_TOO_LARGE,
    BAD_LENGTH,
    BAD_CRC
};

struct DecodeResult {
    DecodeStatus status = DecodeStatus::TOO_SHORT;
    Packet packet;
    std::string diagnostic;

    bool ok() const {
        return status == DecodeStatus::OK;
    }
};

std::vector<uint8_t> encodePacket(const Packet& packet);
DecodeResult decodePacket(const std::vector<uint8_t>& bytes);
uint32_t crc32(const uint8_t* data, std::size_t size);

} // namespace chronosynth::runtime

#endif
