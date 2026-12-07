#include "isp1763.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

namespace {
constexpr uint16_t modeVbusStat = 0x0100;
constexpr uint16_t modeGlobalInterrupt = 0x0008;
constexpr uint16_t modeSoftReset = 0x0010;
// SW Reset (B8h): RESET_HC and RESET_ALL clear themselves; RESET_ATX (bit 3)
// is written 1 then 0 by the software (datasheet table 49).
constexpr uint16_t swResetSelfClearing = 0x0003;
constexpr uint16_t addressEnable = 0x0080;
constexpr uint8_t ctrlStall = 0x01;
constexpr uint8_t ctrlStatus = 0x02;
constexpr uint8_t ctrlDataStage = 0x04;
constexpr uint8_t ctrlValidate = 0x08;
constexpr uint8_t ctrlClearBuffer = 0x10;
constexpr uint16_t ep0MaxPacket = 64;
} // namespace

Isp1763::Isp1763() {
    reset();
}

void Isp1763::reset() {
    _registers.fill(0);
    for (auto &ep : _endpoints) ep = Endpoint{};
    _setupBuffer = Buffer{};
    _dcInterrupt = 0;
    _otgControl = 0x8086;
    _hcInterrupt = 0x0040;
    _statusStage = false;
    _dataStage = false;
    _controlWrite = false;
    endpoint(0, true).length = ep0MaxPacket;
    endpoint(0, false).length = ep0MaxPacket;
    setReg(InterruptConfiguration, 0x00fc);
    setReg(EndpointIndex, 0x0020);
    setReg(0x30, 0x00ff); // DMA Command reads FFh
    setReg(0x38, 0x0001); // DcDMAConfiguration
    setReg(0x3c, 0x0004); // DMA Hardware
    setReg(0x64, 0x0004); // DMA Burst Counter
    setReg(0x80, 0x001e); // Interrupt Pulse Width
    setReg(0xa0, 0x2000); // PORTSC1
    setReg(0xd0, 0x1ba0); // Power Down Control
    setReg(0xd2, 0x03e8);
    setReg(0xa6, 0xffff); // PTD skip maps
    setReg(0xac, 0xffff);
    setReg(0xb2, 0xffff);
    setReg(0xc8, 0x000f); // Edge Interrupt Count
}

void Isp1763::note(const char *what, uint32_t offset, uint32_t value) {
    if (!onAccess) return;
    char text[64];
    std::snprintf(text, sizeof text, "isp1763 %s %02X = %04X", what, offset & 0xff, value);
    onAccess(text);
}

int Isp1763::indexedEndpoint() const {
    return (reg(EndpointIndex) >> 1) & 7;
}

bool Isp1763::indexedIn() const {
    return reg(EndpointIndex) & 1;
}

bool Isp1763::indexedSetup() const {
    return reg(EndpointIndex) & 0x20;
}

Isp1763::Buffer &Isp1763::indexedBuffer() {
    if (indexedSetup()) return _setupBuffer;
    return endpoint(indexedEndpoint(), indexedIn()).buffer;
}

uint16_t Isp1763::indexedMaxPacket() const {
    if (indexedEndpoint() == 0) return ep0MaxPacket;
    const auto &ep = _endpoints[static_cast<size_t>(indexedEndpoint() * 2 + (indexedIn() ? 1 : 0))];
    return static_cast<uint16_t>(ep.maxPacketSize & 0x7ff);
}

uint32_t Isp1763::dcInterrupt() const {
    return _dcInterrupt;
}

void Isp1763::raise(uint32_t bits) {
    _dcInterrupt |= bits;
}

bool Isp1763::interrupt() const {
    const uint32_t enable = static_cast<uint32_t>(reg(DcInterruptEnable)) | static_cast<uint32_t>(reg(DcInterruptEnable + 2)) << 16;
    const bool device = (reg(Mode) & modeGlobalInterrupt) && (_dcInterrupt & enable);
    const bool host = (_hcInterrupt & reg(HcInterruptEnable)) != 0;
    return device || host;
}

uint16_t Isp1763::peek16(uint32_t offset) const {
    offset &= 0xfe;
    switch (offset) {
    case Mode:
        return static_cast<uint16_t>((reg(Mode) & ~modeVbusStat) | (_vbus ? modeVbusStat : 0));
    case DcInterrupt:
        return static_cast<uint16_t>(_dcInterrupt);
    case DcInterrupt + 2:
        return static_cast<uint16_t>(_dcInterrupt >> 16);
    case DcChipId:
        return static_cast<uint16_t>(chipId);
    case DcChipId + 2:
        return static_cast<uint16_t>(chipId >> 16);
    case HcInterrupt:
        return _hcInterrupt;
    case OtgControlSet:
    case OtgControlClear:
        return _otgControl;
    default:
        return reg(offset);
    }
}

uint16_t Isp1763::read16(uint32_t offset) {
    offset &= 0xfe;
    uint16_t value = peek16(offset);
    switch (offset) {
    case DataPort: {
        Buffer &buffer = indexedBuffer();
        const auto byteAt = [&](size_t i) -> uint16_t { return i < buffer.data.size() ? buffer.data[i] : 0; };
        // First byte in the low half (little endian, as the USB byte stream).
        value = static_cast<uint16_t>(byteAt(buffer.position) | byteAt(buffer.position + 1) << 8);
        buffer.position += 2;
        if (buffer.position >= buffer.data.size()) {
            // Completely read: the RX (or setup) buffer is free again.
            buffer.full = false;
        }
        break;
    }
    case BufferLength:
        if (indexedSetup()) value = static_cast<uint16_t>(_setupBuffer.data.size());
        else if (!indexedIn()) {
            const Buffer &buffer = indexedBuffer();
            value = buffer.full ? static_cast<uint16_t>(buffer.data.size()) : 0;
        } else {
            value = endpoint(indexedEndpoint(), true).length;
        }
        break;
    case DcBufferStatus:
        value = indexedBuffer().full ? 1 : 0;
        break;
    case EndpointMaxPacketSize:
        value = endpoint(indexedEndpoint(), indexedIn()).maxPacketSize;
        break;
    case EndpointType:
        value = endpoint(indexedEndpoint(), indexedIn()).type;
        break;
    case ControlFunction:
        value = static_cast<uint16_t>((_statusStage ? ctrlStatus : 0) | (_dataStage ? ctrlDataStage : 0) |
                                      (endpoint(indexedEndpoint(), indexedIn()).stalled ? ctrlStall : 0));
        break;
    default:
        break;
    }
    note("read", offset, value);
    return value;
}

void Isp1763::write16(uint32_t offset, uint16_t value) {
    offset &= 0xfe;
    note("write", offset, value);
    switch (offset) {
    case DcInterrupt:
        _dcInterrupt &= ~static_cast<uint32_t>(value);
        return;
    case DcInterrupt + 2:
        _dcInterrupt &= ~(static_cast<uint32_t>(value) << 16);
        return;
    case HcInterrupt:
        _hcInterrupt = static_cast<uint16_t>(_hcInterrupt & ~value);
        return;
    case DcChipId:
    case DcChipId + 2:
        return; // read only
    case OtgControlSet:
        _otgControl |= value;
        return;
    case OtgControlClear:
        _otgControl = static_cast<uint16_t>(_otgControl & ~value);
        return;
    case Mode:
        if (value & modeSoftReset) {
            const bool vbus = _vbus;
            reset();
            _vbus = vbus;
        }
        setReg(Mode, static_cast<uint16_t>(value & ~modeSoftReset));
        return;
    case SwReset:
        // The OS writes RESET_ALL, then RESET_HC, and polls each until it reads
        // 0 (Usb1763.c assertion 2134 after 100 reads; Print, F9). The host
        // controller registers are not modelled, so there is nothing to reset.
        setReg(SwReset, static_cast<uint16_t>(value & ~swResetSelfClearing));
        return;
    case DataPort: {
        Buffer &buffer = indexedBuffer();
        if (!indexedIn() || indexedSetup()) return; // only TX buffers are written
        if (buffer.full) return;                       // waits for the host
        buffer.data.push_back(static_cast<uint8_t>(value));
        buffer.data.push_back(static_cast<uint8_t>(value >> 8));
        Endpoint &ep = endpoint(indexedEndpoint(), true);
        // Validated automatically when the Buffer Length (packet size) is reached;
        // Buffer Length 0 followed by a dummy write gives a zero-length packet.
        if (buffer.data.size() >= ep.length) {
            buffer.data.resize(ep.length);
            buffer.full = true;
        }
        return;
    }
    case BufferLength:
        endpoint(indexedEndpoint(), indexedIn()).length = value;
        return;
    case EndpointMaxPacketSize: {
        Endpoint &ep = endpoint(indexedEndpoint(), indexedIn());
        ep.maxPacketSize = value;
        ep.length = static_cast<uint16_t>(value & 0x7ff);
        return;
    }
    case EndpointType:
        endpoint(indexedEndpoint(), indexedIn()).type = value;
        return;
    case ControlFunction: {
        Endpoint &ep = endpoint(indexedEndpoint(), indexedIn());
        if (value & ctrlStall) {
            ep.stalled = true;
            if (indexedEndpoint() == 0) endpoint(0, !indexedIn()).stalled = true;
        }
        if (indexedEndpoint() == 0) {
            if (value & ctrlStatus) _statusStage = true;
            if (value & ctrlDataStage) _dataStage = true;
        }
        if ((value & ctrlValidate) && indexedIn() && !ep.buffer.full) {
            // Send what has been written so far (a short packet).
            if (ep.buffer.data.size() > ep.length) ep.buffer.data.resize(ep.length);
            ep.buffer.full = true;
        }
        if ((value & ctrlClearBuffer) && !indexedIn()) {
            ep.buffer = Buffer{};
        }
        return;
    }
    default:
        setReg(offset, value);
        return;
    }
}

uint8_t Isp1763::read8(uint32_t offset) {
    const uint16_t word = read16(offset & ~1u);
    // Big-endian CPU bus: the even address is the high byte.
    return static_cast<uint8_t>((offset & 1) ? word : word >> 8);
}

void Isp1763::write8(uint32_t offset, uint8_t value) {
    // The 68000 drives a byte write on both halves of the data bus, and the
    // chip takes one-byte registers from the low byte (the OS writes them with
    // move.b to the even address, helper $004500FC).
    write16(offset & ~1u, static_cast<uint16_t>(value << 8 | value));
}

// ------------------------------------------------------------------ upstream

void Isp1763::setVbus(bool present) {
    if (present == _vbus) return;
    _vbus = present;
    raise(IntVbus);
}

bool Isp1763::connected() const {
    return _vbus && (_otgControl & 0x0081) == 0x0081;
}

bool Isp1763::deviceEnabled() const {
    return connected() && (reg(Address) & addressEnable);
}

uint8_t Isp1763::deviceAddress() const {
    return static_cast<uint8_t>(reg(Address) & 0x7f);
}

void Isp1763::busReset() {
    setReg(Address, static_cast<uint16_t>(reg(Address) & addressEnable)); // address 0, DEVEN kept
    // A bus reset disables all enabled interrupts except IEBRST.
    setReg(DcInterruptEnable, static_cast<uint16_t>(reg(DcInterruptEnable) & 1));
    setReg(DcInterruptEnable + 2, 0);
    for (auto &ep : _endpoints) {
        ep.buffer = Buffer{};
        ep.stalled = false;
    }
    _setupBuffer = Buffer{};
    _statusStage = _dataStage = _controlWrite = false;
    raise(IntBusReset);
}

void Isp1763::setup(const std::array<uint8_t, 8> &packet) {
    _setupBuffer.data.assign(packet.begin(), packet.end());
    _setupBuffer.full = true;
    _setupBuffer.position = 0;
    endpoint(0, false).stalled = endpoint(0, true).stalled = false;
    endpoint(0, true).buffer = Buffer{}; // a pending IN packet is dropped; unread OUT data stays
    _statusStage = _dataStage = _controlWrite = false;
    raise(IntEp0Setup);
}

std::optional<std::vector<uint8_t>> Isp1763::in(int index, Handshake &handshake) {
    Endpoint &ep = endpoint(index & 7, true);
    if (ep.stalled) {
        handshake = Handshake::Stall;
        return std::nullopt;
    }
    if (ep.buffer.full) {
        std::vector<uint8_t> packet = ep.buffer.data;
        ep.buffer = Buffer{};
        handshake = Handshake::Ack;
        raise(endpointInterrupt(index & 7, true));
        return packet;
    }
    if ((index & 7) == 0 && (_statusStage || (_controlWrite && !endpoint(0, false).buffer.full))) {
        // Status stage of a control OUT (or no-data) transfer: an empty packet.
        // The Neo OS sets STATUS for no-data requests, but on the ISP1763A path
        // it never does after a control write data stage (only its ISP1161
        // driver sends that status, $41FEF2); the chip completes the status
        // stage itself once the firmware has read the OUT data.
        _statusStage = false;
        _controlWrite = false;
        handshake = Handshake::Ack;
        return std::vector<uint8_t>{};
    }
    handshake = Handshake::Nak;
    return std::nullopt;
}

Isp1763::Handshake Isp1763::out(int index, const std::vector<uint8_t> &data) {
    Endpoint &ep = endpoint(index & 7, false);
    if (ep.stalled) return Handshake::Stall;
    if ((index & 7) == 0) {
        if (data.empty()) {
            // Status stage of a control IN transfer.
            if (!_statusStage) return Handshake::Nak;
            _statusStage = false;
            return Handshake::Ack;
        }
        if (!_dataStage) return Handshake::Nak;
    }
    if (ep.buffer.full) return Handshake::Nak;
    if ((index & 7) == 0) _controlWrite = true;
    ep.buffer.data = data;
    ep.buffer.full = true;
    ep.buffer.position = 0;
    raise(endpointInterrupt(index & 7, false));
    return Handshake::Ack;
}

void Isp1763::startOfFrame() {
    raise(IntSof | IntPseudoSof);
    setReg(FrameNumber, static_cast<uint16_t>((reg(FrameNumber) + 1) & 0x7ff));
}

} // namespace matneo
