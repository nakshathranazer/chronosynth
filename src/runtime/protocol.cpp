#include "chronosynth/runtime/protocol.h"

#include <stdexcept>

namespace chronosynth::runtime {
namespace {

void appendU16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>(value & 0xff));
}

void appendU32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xff));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xff));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>(value & 0xff));
}

uint16_t readU16(const std::vector<uint8_t>& data, std::size_t pos) {
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(data[pos]) << 8) |
        static_cast<uint16_t>(data[pos + 1]));
}

uint32_t readU32(const std::vector<uint8_t>& data, std::size_t pos) {
    return (static_cast<uint32_t>(data[pos]) << 24) |
           (static_cast<uint32_t>(data[pos + 1]) << 16) |
           (static_cast<uint32_t>(data[pos + 2]) << 8) |
           static_cast<uint32_t>(data[pos + 3]);
}

bool validType(uint8_t value) {
    return value == static_cast<uint8_t>(MessageType::COMMAND) ||
           value == static_cast<uint8_t>(MessageType::ACK) ||
           value == static_cast<uint8_t>(MessageType::ERROR);
}

DecodeResult failure(DecodeStatus status, const char* message) {
    DecodeResult result;
    result.status = status;
    result.diagnostic = message;
    return result;
}

} // namespace

uint32_t crc32(const uint8_t* data, std::size_t size) {
    uint32_t crc = 0xffffffffu;

    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];

        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }

    return ~crc;
}

std::vector<uint8_t> encodePacket(const Packet& packet) {
    if (packet.payload.size() > kMaxPayloadSize) {
        throw std::invalid_argument("packet payload exceeds maximum size");
    }

    const auto type = static_cast<uint8_t>(packet.type);
    if (!validType(type)) {
        throw std::invalid_argument("invalid packet message type");
    }

    std::vector<uint8_t> bytes;
    bytes.reserve(14 + packet.payload.size());

    bytes.push_back('C');
    bytes.push_back('H');
    bytes.push_back(kProtocolVersion);
    bytes.push_back(type);
    appendU32(bytes, packet.sequence);
    appendU16(bytes, static_cast<uint16_t>(packet.payload.size()));

    bytes.insert(bytes.end(), packet.payload.begin(), packet.payload.end());

    const uint32_t checksum = crc32(bytes.data(), bytes.size());
    appendU32(bytes, checksum);

    return bytes;
}

DecodeResult decodePacket(const std::vector<uint8_t>& bytes) {
    constexpr std::size_t kHeaderSize = 10;
    constexpr std::size_t kCrcSize = 4;

    if (bytes.size() < kHeaderSize + kCrcSize) {
        return failure(DecodeStatus::TOO_SHORT, "packet is shorter than header and CRC");
    }

    if (bytes[0] != 'C' || bytes[1] != 'H') {
        return failure(DecodeStatus::BAD_MAGIC, "invalid packet magic");
    }

    if (bytes[2] != kProtocolVersion) {
        return failure(DecodeStatus::BAD_VERSION, "unsupported protocol version");
    }

    if (!validType(bytes[3])) {
        return failure(DecodeStatus::BAD_TYPE, "invalid message type");
    }

    const uint16_t payloadSize = readU16(bytes, 8);

    if (payloadSize > kMaxPayloadSize) {
        return failure(DecodeStatus::PAYLOAD_TOO_LARGE, "payload exceeds maximum size");
    }

    const std::size_t expectedSize =
        kHeaderSize + static_cast<std::size_t>(payloadSize) + kCrcSize;

    if (bytes.size() != expectedSize) {
        return failure(DecodeStatus::BAD_LENGTH, "packet length does not match payload length");
    }

    const uint32_t expectedCrc = readU32(bytes, bytes.size() - kCrcSize);
    const uint32_t actualCrc = crc32(bytes.data(), bytes.size() - kCrcSize);

    if (expectedCrc != actualCrc) {
        return failure(DecodeStatus::BAD_CRC, "CRC32 mismatch");
    }

    DecodeResult result;
    result.status = DecodeStatus::OK;
    result.packet.type = static_cast<MessageType>(bytes[3]);
    result.packet.sequence = readU32(bytes, 4);
    result.packet.payload.assign(
        bytes.begin() + kHeaderSize,
        bytes.begin() + kHeaderSize + payloadSize);
    result.diagnostic = "OK";

    return result;
}

} // namespace chronosynth::runtime
