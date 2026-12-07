#include "chronosynth/runtime/serial_port.h"

#include <pty.h>
#include <unistd.h>

#include <chrono>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <string>

using chronosynth::runtime::SerialPort;

int main() {
    int master_fd = -1;
    int slave_fd = -1;
    char slave_name[256]{};

    // Create a pseudo-terminal pair.
    assert(::openpty(
        &master_fd,
        &slave_fd,
        slave_name,
        nullptr,
        nullptr) == 0);

    SerialPort port;
    std::string error;

    // Open the slave through the same path used for a real serial device.
    assert(port.open(slave_name, 115200, &error));
    assert(port.isOpen());

    // Test ChronoSynth -> receiver.
    const std::array<uint8_t, 5> outgoing{
        0x43, 0x48, 0x01, 0x02, 0x03
    };

    assert(port.writeAll(
        outgoing.data(), outgoing.size(), 1000, &error));

    std::array<uint8_t, 5> received{};

    const ssize_t count = ::read(
        master_fd, received.data(), received.size());

    assert(count == static_cast<ssize_t>(outgoing.size()));
    assert(received == outgoing);

    // Test receiver -> ChronoSynth.
    const std::array<uint8_t, 4> incoming{
        0x10, 0x20, 0x30, 0x40
    };

    assert(::write(
        master_fd, incoming.data(), incoming.size()) ==
        static_cast<ssize_t>(incoming.size()));

    std::array<uint8_t, 4> host_buffer{};

    assert(port.readExact(
        host_buffer.data(), host_buffer.size(), 1000, &error));

    assert(host_buffer == incoming);

    // Unsupported baud rate must fail.
    SerialPort invalid_port;
    assert(!invalid_port.open(slave_name, 12345, &error));
    assert(!invalid_port.isOpen());

    // No incoming data: read must time out rather than hang.
    std::array<uint8_t, 2> timeout_buffer{};

    const auto start = std::chrono::steady_clock::now();

    assert(!port.readExact(
        timeout_buffer.data(), timeout_buffer.size(), 50, &error));

    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();

    assert(elapsed < 1000);
    assert(error.find("timed out") != std::string::npos);

    // Closed-port operations must fail.
    port.close();
    assert(!port.isOpen());

    assert(!port.writeAll(
        outgoing.data(), outgoing.size(), 100, &error));

    ::close(master_fd);
    ::close(slave_fd);

    std::cout << "All serial-port tests passed.\n";
    return 0;
}
