#include "ir_receiver.h"

#include "dragonball.h"

#include <algorithm>
#include <cmath>

namespace matneo {

namespace {
constexpr int irUart = 1; // UART 2
constexpr int bitsPerCharacter = 10;
} // namespace

void IrReceiver::push(uint8_t value, double baudRate, bool irda) {
    _inbox.push_back({value, irda, baudRate});
}

void IrReceiver::deliver(DragonBall &uart, double seconds) {
    // The light takes one character time per byte.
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
