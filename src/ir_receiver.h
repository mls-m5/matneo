#pragma once

// The receiving end of an IR beam from another program (a socket on the
// desktop, a BroadcastChannel in the web build): bytes arrive with the
// sender's baud rate and IrDA flag, wait in a queue and go into this machine's
// UART 2 no faster than one character time each. A byte is lost when the two
// sides disagree (receiver off, not IrDA, baud rates more than 3 % apart), as
// on real hardware. No I/O: the transport feeds push(). See docs/infrared.md.

#include <cstdint>
#include <deque>

namespace matneo {

class DragonBall;

class IrReceiver {
public:
    // A byte arrived from the other side.
    void push(uint8_t value, double baudRate, bool irda);
    // Feeds queued bytes into `uart` (UART 2) for `seconds` of emulated time
    // at the sender's byte rate.
    void deliver(DragonBall &uart, double seconds);

    bool empty() const { return _inbox.empty(); }
    uint64_t received() const { return _received; }
    uint64_t lost() const { return _lost; }
    // A byte that never reached the receiver counts as lost too (sender side).
    void countLost() { ++_lost; }

private:
    struct Record {
        uint8_t value;
        bool irda;
        double baudRate;
    };

    std::deque<Record> _inbox;
    double _credit = 0; // seconds of line time available for delivery
    uint64_t _received = 0;
    uint64_t _lost = 0;
};

} // namespace matneo
