#include "chronosynth/runtime/protocol.h"

#include <cassert>
#include <iostream>
#include <stdexcept>

using namespace chronosynth::runtime;

int main() {
    // 1. Encode and decode a command packet.
    Packet original;
    original.type = MessageType::COMMAND;
    original.sequence = 0x12345678;
    original.payload = {0x01, 0x02, 0x03, 0x04};

    const auto encoded = encodePacket(original);
    const auto decoded = decodePacket(encoded);

    assert(decoded.ok());
    assert(decoded.packet.type == original.type);
    assert(decoded.packet.sequence == original.sequence);
    assert(decoded.packet.payload == original.payload);
    std::cout << "[PASS] packet round trip\n";

    // 2. Empty payload.
    Packet empty;
    empty.type = MessageType::ACK;
    empty.sequence = 7;

    const auto emptyDecoded = decodePacket(encodePacket(empty));
    assert(emptyDecoded.ok());
    assert(emptyDecoded.packet.payload.empty());
    std::cout << "[PASS] empty payload\n";

    // 3. Corrupt the CRC.
    auto corrupted = encoded;
    corrupted.back() ^= 0x01;

    const auto badCrc = decodePacket(corrupted);
    assert(badCrc.status == DecodeStatus::BAD_CRC);
    std::cout << "[PASS] CRC corruption rejected\n";

    // 4. Invalid magic.
    auto badMagic = encoded;
    badMagic[0] = 'X';

    const auto magicResult = decodePacket(badMagic);
    assert(magicResult.status == DecodeStatus::BAD_MAGIC);
    std::cout << "[PASS] invalid magic rejected\n";

    // 5. Incorrect packet length.
    auto badLength = encoded;
    badLength.pop_back();

    const auto lengthResult = decodePacket(badLength);
    assert(lengthResult.status == DecodeStatus::BAD_LENGTH);
    std::cout << "[PASS] incorrect packet length rejected\n";

    // 6. Oversized payload rejected by encoder.
    Packet oversized;
    oversized.payload.resize(kMaxPayloadSize + 1);

    bool threw = false;
    try {
        (void)encodePacket(oversized);
    } catch (const std::invalid_argument&) {
        threw = true;
    }

    assert(threw);
    std::cout << "[PASS] oversized payload rejected\n";

    std::cout << "All protocol tests passed.\n";
    return 0;
}
