#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace chronosynth::runtime {

class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort();

    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    SerialPort(SerialPort&& other) noexcept;
    SerialPort& operator=(SerialPort&& other) noexcept;

    bool open(const std::string& device,
              unsigned int baud_rate,
              std::string* error = nullptr);

    void close() noexcept;
    bool isOpen() const noexcept;

    // Drop any bytes waiting in the kernel RX buffer.  Used
    // between retry attempts so a stale reply cannot be
    // mistaken for the current one.
    void flush_input() noexcept;

    bool writeAll(const uint8_t* data,
                  std::size_t size,
                  int timeout_ms,
                  std::string* error = nullptr) const;

    bool readExact(uint8_t* data,
                   std::size_t size,
                   int timeout_ms,
                   std::string* error = nullptr) const;

private:
    int fd_ = -1;
};

} // namespace chronosynth::runtime
