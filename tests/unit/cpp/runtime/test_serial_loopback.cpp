// Task 51: UART TX and RX, independently, over a pty loopback.
// Uses the real SerialPort API: writeAll / readExact (bool, timeout, err*).
#include "chronosynth/runtime/protocol.h"
#include "chronosynth/runtime/serial_port.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <pty.h>
#include <string>
#include <unistd.h>
#include <vector>

using namespace chronosynth::runtime;

int main() {
    int master = -1, slave = -1;
    char slave_name[256] = {0};
    assert(openpty(&master, &slave, slave_name, nullptr, nullptr) == 0);
    close(slave);

    SerialPort port;
    std::string err;
    assert(port.open(slave_name, 115200, &err));

    // --- TX
    Packet cmd; cmd.type = MessageType::COMMAND;
    cmd.sequence = 0xABCDEF01u;
    cmd.payload  = {0xDE, 0xAD, 0xBE, 0xEF};
    auto tx = encodePacket(cmd);                    // 10 hdr + 4 payload + 4 crc = 18
    assert(port.writeAll(tx.data(), tx.size(), 1000, &err));

    uint8_t raw[512];
    ssize_t n = ::read(master, raw, sizeof(raw));
    assert(n == static_cast<ssize_t>(tx.size()));
    assert(std::memcmp(raw, tx.data(), static_cast<std::size_t>(n)) == 0);
    std::puts("[PASS] TX: bytes arrive intact at peer");

    // --- RX
    Packet ack; ack.type = MessageType::ACK;
    ack.sequence = cmd.sequence;
    auto rx = encodePacket(ack);                    // 10 hdr + 0 payload + 4 crc = 14
    assert(::write(master, rx.data(), rx.size())
           == static_cast<ssize_t>(rx.size()));

    std::vector<uint8_t> got(rx.size());
    assert(port.readExact(got.data(), got.size(), 500, &err));

    auto dr = decodePacket(got);
    assert(dr.ok());
    assert(dr.packet.type == MessageType::ACK);
    assert(dr.packet.sequence == cmd.sequence);
    std::puts("[PASS] RX: ACK decoded through SerialPort");

    // --- reliability #1: truncated ACK (14 -> 13 bytes)
    //     Below the 14-byte minimum => TOO_SHORT, not BAD_LENGTH.
    std::vector<uint8_t> trunc_ack(rx.begin(), rx.end() - 1);
    auto dtr_ack = decodePacket(trunc_ack);
    assert(!dtr_ack.ok() && dtr_ack.status == DecodeStatus::TOO_SHORT);
    std::puts("[PASS] truncated ACK detected as TOO_SHORT");

    // --- reliability #2: truncated COMMAND (18 -> 17 bytes)
    //     Header survives minimum-size check, but header.plen says 4 while
    //     only 3 payload+crc bytes are present => BAD_LENGTH.
    std::vector<uint8_t> trunc_cmd(tx.begin(), tx.end() - 1);
    auto dtr_cmd = decodePacket(trunc_cmd);
    assert(!dtr_cmd.ok() && dtr_cmd.status == DecodeStatus::BAD_LENGTH);
    std::puts("[PASS] truncated COMMAND detected as BAD_LENGTH");

    port.flush_input();
    std::puts("[PASS] flush_input() callable on empty buffer");

    port.close();
    ::close(master);
    std::puts("test_serial_loopback: PASS");
    return 0;
}
