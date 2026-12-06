#pragma once

// The IR beam between two running matneo programs on one computer, over a Unix
// domain socket (Linux/POSIX; not in the core and not in the web build). The
// first program to open the path listens, the second connects. Each byte that
// leaves UART 2 is sent with the sender's baud rate and IrDA flag; the receiver
// feeds the bytes into its own UART 2 no faster than its baud rate allows and
// drops them when the two sides disagree (receiver off, other baud rate).
// See docs/infrared.md.

#include <cstdint>
#include <deque>
#include <string>

namespace matneo {

class DragonBall;

class IrSocket {
public:
    // Opens `path`: connects when another program listens there, otherwise
    // listens (a stale socket file is replaced). Throws std::runtime_error.
    explicit IrSocket(std::string path);
    ~IrSocket();
    IrSocket(const IrSocket &) = delete;
    IrSocket &operator=(const IrSocket &) = delete;

    // A byte left this machine's UART 2.
    void send(uint8_t value, double baudRate, bool irda);
    // Accepts the peer, reads what has arrived and feeds received bytes into
    // `uart` (UART 2) for `seconds` of emulated time at the peer's byte rate.
    void poll(DragonBall &uart, double seconds);

    bool connected() const { return _fd >= 0; }
    bool listening() const { return _listenFd >= 0; }
    uint64_t received() const { return _received; }
    uint64_t lost() const { return _lost; }

private:
    struct Record {
        uint8_t value;
        bool irda;
        double baudRate;
    };

    void closePeer();

    std::string _path;
    int _listenFd = -1;
    int _fd = -1;
    std::deque<Record> _inbox;
    std::string _partial; // bytes of an incomplete record
    double _credit = 0;   // seconds of line time available for delivery
    uint64_t _received = 0;
    uint64_t _lost = 0;
};

} // namespace matneo
