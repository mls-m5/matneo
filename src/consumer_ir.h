#pragma once

// Consumer infrared (TV remote) frames from what UART 2 sends, for checking
// IR Terminal's remote mode in the emulator (docs/ir-hardware.md): the bytes'
// bit timeline becomes LED on/off intervals, carrier pulses close together
// merge into marks, and the marks are decoded as NEC frames.

#include <cstdint>
#include <string>
#include <vector>

namespace matneo {

struct IrUartByte {
    double end = 0;         // seconds, when the stop bit ended
    uint8_t value = 0;
    double bitSeconds = 0;  // one bit time
    bool ledOnForZero = true; // TXPOL set (NRZ) or IrDA pulses: a 0 bit lights the LED
};

struct IrMark {
    double start = 0;
    double end = 0;
    int pulses = 0; // carrier pulses merged into it
};

// Lit intervals merged into marks: pulses less than `maxGap` seconds apart
// belong to one mark (a carrier period is two bit times).
std::vector<IrMark> irMarks(const std::vector<IrUartByte> &bytes, double maxGap = 60e-6);

struct NecFrame {
    bool repeat = false;
    uint16_t address = 0; // 8 bits, or 16 when extended
    bool extended = false;
    uint8_t command = 0;
};

// NEC frames (9 ms + 4.5 ms header and 32 bits, or the 9 ms + 2.25 ms repeat
// code), with 25 % tolerance on every length. Marks that do not fit are skipped.
std::vector<NecFrame> decodeNec(const std::vector<IrMark> &marks);
std::string describe(const NecFrame &frame);

} // namespace matneo
