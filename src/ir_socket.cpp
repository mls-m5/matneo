#include "ir_socket.h"

#include "dragonball.h"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace matneo {

namespace {

constexpr int irUart = 1;    // UART 2
constexpr size_t recordSize = 6; // value, flags, baud rate (32-bit little endian)
constexpr int bitsPerCharacter = 10;

sockaddr_un address(const std::string &path) {
    sockaddr_un result{};
    result.sun_family = AF_UNIX;
    if (path.size() >= sizeof result.sun_path) throw std::runtime_error("IR socket path too long: " + path);
    std::memcpy(result.sun_path, path.c_str(), path.size() + 1);
    return result;
}

void nonBlocking(int fd) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

} // namespace

IrSocket::IrSocket(std::string path) : _path(std::move(path)) {
    const sockaddr_un where = address(_path);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) throw std::runtime_error(std::string{"socket: "} + std::strerror(errno));
    if (connect(fd, reinterpret_cast<const sockaddr *>(&where), sizeof where) == 0) {
        _fd = fd;
        nonBlocking(_fd);
        return;
    }
    // Nobody listens: become the listening side.
    unlink(_path.c_str());
    if (bind(fd, reinterpret_cast<const sockaddr *>(&where), sizeof where) != 0 || listen(fd, 1) != 0) {
        const std::string error = std::strerror(errno);
        close(fd);
        throw std::runtime_error("IR socket " + _path + ": " + error);
    }
    _listenFd = fd;
    nonBlocking(_listenFd);
}

IrSocket::~IrSocket() {
    closePeer();
    if (_listenFd >= 0) {
        close(_listenFd);
        unlink(_path.c_str());
    }
}

void IrSocket::closePeer() {
    if (_fd >= 0) close(_fd);
    _fd = -1;
    _partial.clear();
}

void IrSocket::send(uint8_t value, double baudRate, bool irda) {
    if (_fd < 0) {
        ++_lost; // nobody there: the light goes nowhere
        return;
    }
    const auto baud = static_cast<uint32_t>(std::lround(baudRate));
    const uint8_t record[recordSize] = {value,
                                        static_cast<uint8_t>(irda ? 1 : 0),
                                        static_cast<uint8_t>(baud),
                                        static_cast<uint8_t>(baud >> 8),
                                        static_cast<uint8_t>(baud >> 16),
                                        static_cast<uint8_t>(baud >> 24)};
    if (::send(_fd, record, recordSize, MSG_NOSIGNAL) != static_cast<ssize_t>(recordSize)) {
        ++_lost;
        if (errno != EAGAIN && errno != EWOULDBLOCK) closePeer();
    }
}

void IrSocket::poll(DragonBall &uart, double seconds) {
    if (_fd < 0 && _listenFd >= 0) {
        const int fd = accept(_listenFd, nullptr, nullptr);
        if (fd >= 0) {
            _fd = fd;
            nonBlocking(_fd);
        }
    }
    if (_fd >= 0) {
        char buffer[1536];
        for (;;) {
            const ssize_t count = recv(_fd, buffer, sizeof buffer, 0);
            if (count > 0) {
                _partial.append(buffer, static_cast<size_t>(count));
                continue;
            }
            if (count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) closePeer(); // peer gone
            break;
        }
        size_t at = 0;
        for (; at + recordSize <= _partial.size(); at += recordSize) {
            const auto *r = reinterpret_cast<const uint8_t *>(_partial.data() + at);
            const uint32_t baud = r[2] | r[3] << 8 | r[4] << 16 | static_cast<uint32_t>(r[5]) << 24;
            _inbox.push_back({r[0], r[1] != 0, static_cast<double>(baud)});
        }
        _partial.erase(0, at);
    }

    // Deliver at the sender's byte rate: the light takes one character time per byte.
    _credit += seconds;
    while (!_inbox.empty()) {
        const Record &record = _inbox.front();
        const double characterTime = bitsPerCharacter / std::max(record.baudRate, 1.0);
        if (_credit < characterTime) break;
        _credit -= characterTime;
        const double expected = uart.uartBaudRate(irUart);
        const bool ok = uart.uartReceiverOn(irUart) && record.irda && uart.uartIrda(irUart) &&
                        std::abs(record.baudRate - expected) <= 0.03 * expected;
        if (ok) {
            uart.receiveUart(irUart, record.value);
            ++_received;
        } else {
            ++_lost;
        }
        _inbox.pop_front();
    }
    if (_inbox.empty()) _credit = std::min(_credit, 0.0); // no saving up line time while idle
}

} // namespace matneo
