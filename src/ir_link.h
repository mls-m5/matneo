#pragma once

// An infrared beam between two emulated Neos in one process: every byte that
// one machine's UART 2 finishes sending arrives in the other machine's UART 2
// receiver. A byte only gets through when the receiver is on, both UARTs are
// in IrDA mode and their baud rates agree within 3 %; otherwise it is lost, as
// on real hardware. Run the two machines in small lockstep slices (shorter than
// a character, see IrLink::slice) so the delay stays below one byte time.
// See docs/infrared.md.

#include "machine.h"

#include <cstdint>
#include <functional>

namespace matneo {

class IrLink {
public:
    // Every byte on the beam: `from` is 0 for machine a, 1 for machine b;
    // `delivered` is false when the other side could not receive it.
    std::function<void(int from, uint8_t value, bool delivered)> onByte;

    // Hooks both machines' UART transmit callbacks (the previous handlers are
    // still called). The machines must outlive the link.
    IrLink(Machine &a, Machine &b);
    ~IrLink();
    IrLink(const IrLink &) = delete;
    IrLink &operator=(const IrLink &) = delete;

    // Recommended lockstep slice in seconds (a fraction of a 115200 baud byte).
    static constexpr double slice = 50e-6;

    uint64_t delivered() const { return _delivered; }
    uint64_t lost() const { return _lost; }

    // True when a byte sent by `from` at its current baud rate can be received by `to`.
    static bool compatible(DragonBall &from, DragonBall &to);

private:
    void transmitted(int from, uint8_t value);

    Machine &_a;
    Machine &_b;
    std::function<void(int, uint8_t)> _previous[2];
    uint64_t _delivered = 0;
    uint64_t _lost = 0;
};

} // namespace matneo
