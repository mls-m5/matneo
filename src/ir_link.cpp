#include "ir_link.h"

#include <cmath>

namespace matneo {

namespace {
constexpr int irUart = 1; // UART 2
} // namespace

IrLink::IrLink(Machine &a, Machine &b) : _a(a), _b(b) {
    Machine *machines[2] = {&a, &b};
    for (int side = 0; side < 2; ++side) {
        auto &uart = machines[side]->dragonBall().onUartTransmit;
        _previous[side] = uart;
        uart = [this, side](int index, uint8_t value) {
            if (_previous[side]) _previous[side](index, value);
            if (index == irUart) transmitted(side, value);
        };
    }
}

IrLink::~IrLink() {
    _a.dragonBall().onUartTransmit = _previous[0];
    _b.dragonBall().onUartTransmit = _previous[1];
}

bool IrLink::compatible(DragonBall &from, DragonBall &to) {
    if (!to.uartReceiverOn(irUart) || !from.uartIrda(irUart) || !to.uartIrda(irUart)) return false;
    const double sent = from.uartBaudRate(irUart);
    const double expected = to.uartBaudRate(irUart);
    return std::abs(sent - expected) <= 0.03 * expected;
}

void IrLink::transmitted(int from, uint8_t value) {
    DragonBall &sender = (from == 0 ? _a : _b).dragonBall();
    DragonBall &receiver = (from == 0 ? _b : _a).dragonBall();
    const bool ok = compatible(sender, receiver);
    if (ok) {
        receiver.receiveUart(irUart, value);
        ++_delivered;
    } else {
        ++_lost;
    }
    if (onByte) onByte(from, value, ok);
}

} // namespace matneo
