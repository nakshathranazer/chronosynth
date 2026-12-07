#include "chronosynth/runtime/serial_port.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

namespace chronosynth::runtime {
namespace {

void setError(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

bool getBaudConstant(unsigned int baud, speed_t& speed) {
    switch (baud) {
        case 9600:   speed = B9600;   return true;
        case 19200:  speed = B19200;  return true;
        case 38400:  speed = B38400;  return true;
        case 57600:  speed = B57600;  return true;
        case 115200: speed = B115200; return true;
        default: return false;
    }
}

int remainingMilliseconds(
    const std::chrono::steady_clock::time_point& deadline) {

    const auto now = std::chrono::steady_clock::now();

    if (now >= deadline) {
        return 0;
    }

    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - now).count();

    return static_cast<int>(remaining > 0 ? remaining : 1);
}

bool waitForFd(
    int fd,
    short events,
    const std::chrono::steady_clock::time_point& deadline,
    std::string* error) {

    while (true) {
        pollfd descriptor{};
        descriptor.fd = fd;
        descriptor.events = events;

        const int timeout = remainingMilliseconds(deadline);

        if (timeout == 0) {
            setError(error, "Serial operation timed out");
            return false;
        }

        const int result = ::poll(&descriptor, 1, timeout);

        if (result > 0) {
            if (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                setError(error, "Serial device reported an error or hangup");
                return false;
            }

            if (descriptor.revents & events) {
                return true;
            }

            continue;
        }

        if (result == 0) {
            setError(error, "Serial operation timed out");
            return false;
        }

        if (errno == EINTR) {
            continue;
        }

        setError(error, std::string("poll failed: ") + std::strerror(errno));
        return false;
    }
}

} // namespace

SerialPort::~SerialPort() {
    close();
}

SerialPort::SerialPort(SerialPort&& other) noexcept
    : fd_(other.fd_) {
    other.fd_ = -1;
}

SerialPort& SerialPort::operator=(SerialPort&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        other.fd_ = -1;
    }

    return *this;
}

bool SerialPort::open(
    const std::string& device,
    unsigned int baud_rate,
    std::string* error) {

    close();

    speed_t speed;
    if (!getBaudConstant(baud_rate, speed)) {
        setError(error, "Unsupported baud rate");
        return false;
    }

    const int fd = ::open(
        device.c_str(),
        O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);

    if (fd < 0) {
        setError(error, std::string("Cannot open serial device: ") +
                        std::strerror(errno));
        return false;
    }

    termios settings{};

    if (::tcgetattr(fd, &settings) != 0) {
        setError(error, std::string("tcgetattr failed: ") +
                        std::strerror(errno));
        ::close(fd);
        return false;
    }

    ::cfmakeraw(&settings);

    settings.c_cflag &= ~CSIZE;
    settings.c_cflag |= CS8 | CLOCAL | CREAD;
    settings.c_cflag &= ~(PARENB | CSTOPB);

#ifdef CRTSCTS
    settings.c_cflag &= ~CRTSCTS;
#endif

    settings.c_cc[VMIN] = 0;
    settings.c_cc[VTIME] = 0;

    if (::cfsetispeed(&settings, speed) != 0 ||
        ::cfsetospeed(&settings, speed) != 0) {
        setError(error, std::string("Failed to set baud rate: ") +
                        std::strerror(errno));
        ::close(fd);
        return false;
    }

    if (::tcsetattr(fd, TCSANOW, &settings) != 0) {
        setError(error, std::string("tcsetattr failed: ") +
                        std::strerror(errno));
        ::close(fd);
        return false;
    }

    ::tcflush(fd, TCIOFLUSH);

    fd_ = fd;
    return true;
}

void SerialPort::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool SerialPort::isOpen() const noexcept {
    return fd_ >= 0;
}

bool SerialPort::writeAll(
    const uint8_t* data,
    std::size_t size,
    int timeout_ms,
    std::string* error) const {

    if (fd_ < 0) {
        setError(error, "Serial port is not open");
        return false;
    }

    if ((!data && size != 0) || timeout_ms < 0) {
        setError(error, "Invalid write arguments");
        return false;
    }

    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(timeout_ms);

    std::size_t written = 0;

    while (written < size) {
        const ssize_t result =
            ::write(fd_, data + written, size - written);

        if (result > 0) {
            written += static_cast<std::size_t>(result);
            continue;
        }

        if (result < 0 && errno == EINTR) {
            continue;
        }

        if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!waitForFd(fd_, POLLOUT, deadline, error)) {
                return false;
            }
            continue;
        }

        setError(error, std::string("Serial write failed: ") +
                        std::strerror(errno));
        return false;
    }

    return true;
}

bool SerialPort::readExact(
    uint8_t* data,
    std::size_t size,
    int timeout_ms,
    std::string* error) const {

    if (fd_ < 0) {
        setError(error, "Serial port is not open");
        return false;
    }

    if ((!data && size != 0) || timeout_ms < 0) {
        setError(error, "Invalid read arguments");
        return false;
    }

    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(timeout_ms);

    std::size_t received = 0;

    while (received < size) {
        const ssize_t result =
            ::read(fd_, data + received, size - received);

        if (result > 0) {
            received += static_cast<std::size_t>(result);
            continue;
        }

        if (result < 0 && errno == EINTR) {
            continue;
        }

        if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!waitForFd(fd_, POLLIN, deadline, error)) {
                return false;
            }
            continue;
        }

        if (result == 0) {
            if (!waitForFd(fd_, POLLIN, deadline, error)) {
                return false;
            }
            continue;
        }

        setError(error, std::string("Serial read failed: ") +
                        std::strerror(errno));
        return false;
    }

    return true;
}


void SerialPort::flush_input() noexcept {
    if (fd_ >= 0) ::tcflush(fd_, TCIFLUSH);
}
} // namespace chronosynth::runtime
