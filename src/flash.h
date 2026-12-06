#pragma once

// NOR flash with the AMD/ST command set, modelled on the ST M29W320EB (32 Mbit,
// 4 MiB, x16, bottom boot) that the Neo's System 3 drives at $400000. Offsets are
// byte offsets into the chip. The CPU sees the chip big-endian on a 16-bit bus.
// Erase and program finish at once, so status polling (DQ7 data polling, DQ6
// toggle) always reads "done". See docs/flash.md.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace matneo {

class Flash {
public:
    static constexpr uint32_t kSize = 4 * 1024 * 1024;
    static constexpr uint16_t kManufacturerId = 0x0020; // ST
    static constexpr uint16_t kDeviceId = 0x2257;       // M29W320EB (bottom boot)

    enum class Mode {
        ReadArray,
        Unlock1,      // got AA at $555
        Unlock2,      // got AA, 55: waiting for the command
        Program,      // got A0: the next write is the data
        EraseUnlock1, // got 80: waiting for the second AA
        EraseUnlock2,
        EraseCommand, // waiting for 10 (chip) or 30 (block)
        Autoselect,   // manufacturer/device ID and block protection
        CfiQuery,
        Bypass,        // unlock bypass: A0 programs without unlock cycles
        BypassProgram, // got A0 in bypass mode
        BypassReset,   // got 90 in bypass mode, waiting for 00
    };

    // Called for every program (offset, 2 or 1 bytes) and erase (start, size)
    // when set; for logging what firmware does with the flash.
    enum class Operation { Program, BlockErase, ChipErase };
    std::function<void(Operation, uint32_t offset, uint32_t size)> onOperation;

    Flash();

    // Back to read-array mode (the chip's RP/RESET pin). Contents are kept.
    void reset();

    // CPU accesses. `offset` is relative to the start of the chip and wraps at kSize.
    // read16 and write16 need an even offset; read8/write8 pick the byte lane
    // (even = D15..8, odd = D7..0). A 68000 byte write drives the byte on both
    // halves of the bus, so commands written with write8 work at any offset.
    uint16_t read16(uint32_t offset) const;
    uint8_t read8(uint32_t offset) const;
    void write16(uint32_t offset, uint16_t value);
    void write8(uint32_t offset, uint8_t value);

    // Raw contents (big-endian words), for loading images and saving.
    std::span<const uint8_t> data() const { return _bytes; }
    std::span<uint8_t> data() { return _bytes; }
    // Copies `image` to `offset` (no flash semantics, does not set dirty).
    void load(uint32_t offset, std::span<const uint8_t> image);
    // Every byte back to the erased value $FF.
    void eraseAll();

    // Set when program or erase changed the contents; the frontend saves and clears it.
    bool dirty() const { return _dirty; }
    void clearDirty() { _dirty = false; }

    Mode mode() const { return _mode; }

    // Erase block containing `offset`: 8 blocks of 8 KiB at the bottom, then
    // 63 blocks of 64 KiB.
    static uint32_t blockStart(uint32_t offset);
    static uint32_t blockSize(uint32_t offset);
    // CFI query table word at word address `index` ($10 = 'Q').
    static uint16_t cfiWord(uint32_t index);

private:
    void command(uint32_t offset, uint16_t value, uint16_t laneMask);
    void program(uint32_t offset, uint16_t value, uint16_t laneMask);
    void erase(uint32_t start, uint32_t size);
    uint16_t arrayWord(uint32_t offset) const;

    std::vector<uint8_t> _bytes;
    Mode _mode = Mode::ReadArray;
    bool _dirty = false;
};

} // namespace matneo
