#include "flash.h"

#include <algorithm>

namespace matneo {

namespace {

constexpr uint32_t kWordUnlock1 = 0x555; // word addresses, decoded on A10..A0
constexpr uint32_t kWordUnlock2 = 0x2aa;
constexpr uint32_t kWordCfi = 0x55;
constexpr uint32_t kBootBlockArea = 0x10000; // 8 x 8 KiB parameter blocks
constexpr uint32_t kBootBlockSize = 0x2000;
constexpr uint32_t kMainBlockSize = 0x10000;

} // namespace

Flash::Flash() : _bytes(kSize, 0xff) {}

void Flash::reset() {
    _mode = Mode::ReadArray;
}

uint16_t Flash::arrayWord(uint32_t offset) const {
    return static_cast<uint16_t>(_bytes[offset] << 8 | _bytes[offset + 1]);
}

uint16_t Flash::read16(uint32_t offset) const {
    offset = (offset % kSize) & ~1u;
    const uint32_t word = offset >> 1;
    switch (_mode) {
    case Mode::Autoselect:
        // Selected by A1..A0 only (datasheet table 3).
        switch (word & 3) {
        case 0:
            return kManufacturerId;
        case 1:
            return kDeviceId;
        case 2:
            return 0; // block protection status: no block is protected
        default:
            return 0; // extended block verify code: not factory locked
        }
    case Mode::CfiQuery:
        return cfiWord(word & 0xff);
    default:
        // Program and erase complete immediately, so DQ7 polling sees the true
        // data and DQ6 never toggles: every read returns the array.
        return arrayWord(offset);
    }
}

uint8_t Flash::read8(uint32_t offset) const {
    const uint16_t word = read16(offset);
    return static_cast<uint8_t>((offset & 1) ? word : word >> 8);
}

void Flash::write16(uint32_t offset, uint16_t value) {
    command((offset % kSize) & ~1u, value, 0xffff);
}

void Flash::write8(uint32_t offset, uint8_t value) {
    offset %= kSize;
    const uint16_t laneMask = (offset & 1) ? 0x00ff : 0xff00;
    // The 68000 drives a byte write on both data bus halves.
    command(offset & ~1u, static_cast<uint16_t>(value << 8 | value), laneMask);
}

void Flash::command(uint32_t offset, uint16_t value, uint16_t laneMask) {
    const uint32_t word = (offset >> 1) & 0x7ff;
    const uint8_t data = static_cast<uint8_t>(value); // commands are on DQ7..DQ0
    const bool atUnlock1 = word == kWordUnlock1;
    const bool atUnlock2 = word == kWordUnlock2;

    switch (_mode) {
    case Mode::Program:
        program(offset, value, laneMask);
        _mode = Mode::ReadArray;
        return;
    case Mode::BypassProgram:
        program(offset, value, laneMask);
        _mode = Mode::Bypass;
        return;
    default:
        break;
    }

    // Read/Reset works in every state except while a program cycle waits for data.
    // In unlock bypass mode it is ignored (only 90 00 leaves bypass).
    if (data == 0xf0 && _mode != Mode::Bypass && _mode != Mode::BypassReset) {
        _mode = Mode::ReadArray;
        return;
    }

    switch (_mode) {
    case Mode::ReadArray:
        if (atUnlock1 && data == 0xaa) {
            _mode = Mode::Unlock1;
        } else if (word == kWordCfi && data == 0x98) {
            _mode = Mode::CfiQuery;
        }
        // Anything else (stray 90/00, erase suspend B0, resume 30) is ignored.
        break;
    case Mode::Unlock1:
        _mode = (atUnlock2 && data == 0x55) ? Mode::Unlock2 : Mode::ReadArray;
        break;
    case Mode::Unlock2:
        if (!atUnlock1) {
            _mode = Mode::ReadArray;
            break;
        }
        switch (data) {
        case 0x90:
            _mode = Mode::Autoselect;
            break;
        case 0xa0:
            _mode = Mode::Program;
            break;
        case 0x80:
            _mode = Mode::EraseUnlock1;
            break;
        case 0x20:
            _mode = Mode::Bypass;
            break;
        default:
            _mode = Mode::ReadArray;
            break;
        }
        break;
    case Mode::EraseUnlock1:
        _mode = (atUnlock1 && data == 0xaa) ? Mode::EraseUnlock2 : Mode::ReadArray;
        break;
    case Mode::EraseUnlock2:
        _mode = (atUnlock2 && data == 0x55) ? Mode::EraseCommand : Mode::ReadArray;
        break;
    case Mode::EraseCommand:
        if (atUnlock1 && data == 0x10) {
            erase(0, kSize);
            if (onOperation) onOperation(Operation::ChipErase, 0, kSize);
        } else if (data == 0x30) {
            erase(blockStart(offset), blockSize(offset));
            if (onOperation) onOperation(Operation::BlockErase, blockStart(offset), blockSize(offset));
        }
        _mode = Mode::ReadArray;
        break;
    case Mode::Autoselect:
        if (word == kWordCfi && data == 0x98) _mode = Mode::CfiQuery;
        break;
    case Mode::CfiQuery:
        break; // only F0 leaves query mode
    case Mode::Bypass:
        if (data == 0xa0) {
            _mode = Mode::BypassProgram;
        } else if (data == 0x90) {
            _mode = Mode::BypassReset;
        }
        break;
    case Mode::BypassReset:
        _mode = data == 0x00 ? Mode::ReadArray : Mode::Bypass;
        break;
    case Mode::Program:
    case Mode::BypassProgram:
        break; // handled above
    }
}

void Flash::program(uint32_t offset, uint16_t value, uint16_t laneMask) {
    if (onOperation) onOperation(Operation::Program, offset, laneMask == 0xffff ? 2 : 1);
    // Programming can only clear bits. Bits outside the written lane stay as they are.
    const uint16_t old = arrayWord(offset);
    const uint16_t result = old & static_cast<uint16_t>(value | ~laneMask);
    if (result == old) return;
    _bytes[offset] = static_cast<uint8_t>(result >> 8);
    _bytes[offset + 1] = static_cast<uint8_t>(result);
    _dirty = true;
}

void Flash::erase(uint32_t start, uint32_t size) {
    std::fill_n(_bytes.begin() + start, size, uint8_t{0xff});
    _dirty = true;
}

void Flash::load(uint32_t offset, std::span<const uint8_t> image) {
    if (offset >= kSize) return;
    const size_t count = std::min<size_t>(image.size(), kSize - offset);
    std::copy_n(image.begin(), count, _bytes.begin() + offset);
}

void Flash::eraseAll() {
    std::fill(_bytes.begin(), _bytes.end(), uint8_t{0xff});
}

uint32_t Flash::blockStart(uint32_t offset) {
    offset %= kSize;
    return offset - offset % blockSize(offset);
}

uint32_t Flash::blockSize(uint32_t offset) {
    return (offset % kSize) < kBootBlockArea ? kBootBlockSize : kMainBlockSize;
}

uint16_t Flash::cfiWord(uint32_t index) {
    // CFI query data of the M29W320EB in x16 mode: ST M29W320ET/EB datasheet
    // Rev 9, appendix B, tables 24-27. The 64-bit security number ($61..$64) reads
    // as zero. The Neo firmware reads 'QRY', the command set ($13), the size ($27)
    // and the erase regions ($2C..$34), see docs/flash.md.
    switch (index) {
    // Query identification
    case 0x10: return 'Q';
    case 0x11: return 'R';
    case 0x12: return 'Y';
    case 0x13: return 0x02; // primary command set: AMD/Fujitsu standard
    case 0x14: return 0x00;
    case 0x15: return 0x40; // primary extended table at $40
    case 0x16: return 0x00;
    case 0x17: return 0x00; // no alternate command set
    case 0x18: return 0x00;
    case 0x19: return 0x00;
    case 0x1a: return 0x00;
    // System interface
    case 0x1b: return 0x27; // Vcc min 2.7 V
    case 0x1c: return 0x36; // Vcc max 3.6 V
    case 0x1d: return 0xb5; // Vpp min 11.5 V
    case 0x1e: return 0xc5; // Vpp max 12.5 V
    case 0x1f: return 0x04; // typical word program 2^4 us
    case 0x20: return 0x00; // no write buffer
    case 0x21: return 0x0a; // typical block erase 2^10 ms
    case 0x22: return 0x00; // chip erase time not given
    case 0x23: return 0x04; // max word program 2^4 x typical
    case 0x24: return 0x00;
    case 0x25: return 0x03; // max block erase 2^3 x typical
    case 0x26: return 0x00;
    // Device geometry
    case 0x27: return 0x16; // 2^22 bytes = 4 MiB
    case 0x28: return 0x02; // x8/x16 interface
    case 0x29: return 0x00;
    case 0x2a: return 0x00; // no multi-byte write
    case 0x2b: return 0x00;
    case 0x2c: return 0x02; // two erase block regions
    case 0x2d: return 0x07; // region 1: 8 blocks
    case 0x2e: return 0x00;
    case 0x2f: return 0x20; //   of $20 x 256 = 8 KiB
    case 0x30: return 0x00;
    case 0x31: return 0x3e; // region 2: 63 blocks
    case 0x32: return 0x00;
    case 0x33: return 0x00; //   of $100 x 256 = 64 KiB
    case 0x34: return 0x01;
    // Primary algorithm extended query
    case 0x40: return 'P';
    case 0x41: return 'R';
    case 0x42: return 'I';
    case 0x43: return '1';
    case 0x44: return '1';
    case 0x45: return 0x00; // address sensitive unlock required
    case 0x46: return 0x02; // erase suspend: read and write
    case 0x47: return 0x01; // block protection: 1 block per group
    case 0x48: return 0x01; // temporary block unprotect supported
    case 0x49: return 0x04; // block protect/unprotect scheme
    case 0x4a: return 0x00; // no simultaneous operation
    case 0x4b: return 0x00; // no burst mode
    case 0x4c: return 0x00; // no page mode
    case 0x4d: return 0xb5; // Vpp min
    case 0x4e: return 0xc5; // Vpp max
    case 0x4f: return 0x02; // bottom boot
    default: return 0x00;
    }
}

} // namespace matneo
