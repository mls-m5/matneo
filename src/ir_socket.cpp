#include "ir_socket.h"

#include "dragonball.h"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace matneo {

namespace {

constexpr int irUart = 1;    // UART 2
constexpr size_t recordSize = 6; // value, flags, baud rate (32-bit little endian)
constexpr int bitsPerCharacter = 10;
constexpr size_t maxOutbox = size_t{1} << 20;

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
    address(_path); // checks the length
    listenOrConnect();
}

IrSocket::~IrSocket() {
    closePeer();
    if (_listenFd >= 0) {
        close(_listenFd);
        // Remove the file only while it is still ours.
        struct stat info {};
        if (stat(_path.c_str(), &info) == 0 && info.st_ino == _listenInode) unlink(_path.c_str());
    }
}

// Connects to a program listening on the path; false when nobody answers.
bool IrSocket::tryConnect() {
    const sockaddr_un where = address(_path);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) throw std::runtime_error(std::string{"socket: "} + std::strerror(errno));
    if (connect(fd, reinterpret_cast<const sockaddr *>(&where), sizeof where) == 0) {
        _fd = fd;
        nonBlocking(_fd);
        return true;
    }
    const int error = errno;
    close(fd);
    // A socket file nobody listens on is left over from an earlier run.
    if (error == ECONNREFUSED) unlink(_path.c_str());
    return false;
}

// Connect first; listen only when nobody answers. If another program binds the
// path between our connect and bind, connect to it instead.
void IrSocket::listenOrConnect() {
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (tryConnect()) return;
        const sockaddr_un where = address(_path);
        const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) throw std::runtime_error(std::string{"socket: "} + std::strerror(errno));
        if (bind(fd, reinterpret_cast<const sockaddr *>(&where), sizeof where) == 0 && listen(fd, 1) == 0) {
            struct stat info {};
            stat(_path.c_str(), &info);
            _listenFd = fd;
            _listenInode = static_cast<unsigned long>(info.st_ino);
            nonBlocking(_listenFd);
            return;
        }
        const int error = errno;
        close(fd);
        if (error != EADDRINUSE) throw std::runtime_error("IR socket " + _path + ": " + std::strerror(error));
        usleep(1000); // somebody bound it just now: try to connect again
    }
    throw std::runtime_error("IR socket " + _path + ": neither connect nor listen worked");
}

// While waiting for a peer: if the socket file is no longer ours (another
// program that started at the same moment replaced it), connect to that one.
void IrSocket::checkListener() {
    if (_listenFd < 0 || _fd >= 0) return;
    if (--_checkCountdown > 0) return;
    _checkCountdown = 100; // poll is called every millisecond: check ten times a second
    struct stat info {};
    if (stat(_path.c_str(), &info) == 0 && info.st_ino == _listenInode) return;
    close(_listenFd);
    _listenFd = -1;
    _listenInode = 0;
    listenOrConnect();
}

void IrSocket::closePeer() {
    if (_fd >= 0) close(_fd);
    _fd = -1;
    _partial.clear();
    _outbox.clear();
}

void IrSocket::flush() {
    while (_fd >= 0 && !_outbox.empty()) {
        const ssize_t count = ::send(_fd, _outbox.data(), _outbox.size(), MSG_NOSIGNAL);
        if (count > 0) {
            _outbox.erase(0, static_cast<size_t>(count));
            continue;
        }
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return; // later
        closePeer(); // the peer is gone
    }
}

void IrSocket::send(uint8_t value, double baudRate, bool irda) {
    if (_fd < 0 || _outbox.size() + recordSize > maxOutbox) {
        ++_lost; // nobody there (or far behind): the light goes nowhere
        return;
    }
    const auto baud = static_cast<uint32_t>(std::lround(baudRate));
    const char record[recordSize] = {static_cast<char>(value),
                                     static_cast<char>(irda ? 1 : 0),
                                     static_cast<char>(baud),
                                     static_cast<char>(baud >> 8),
                                     static_cast<char>(baud >> 16),
                                     static_cast<char>(baud >> 24)};
    _outbox.append(record, recordSize);
    flush();
}

void IrSocket::poll(DragonBall &uart, double seconds) {
    checkListener();
    flush();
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
