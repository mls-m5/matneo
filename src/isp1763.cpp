#include "isp1763.h"

#include "usb_printer.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

namespace {
constexpr uint16_t modeVbusStat = 0x0100;
constexpr uint16_t modeGlobalInterrupt = 0x0008;
constexpr uint16_t modeSoftReset = 0x0010;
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
    resetHost();
    std::fill(_memory.begin(), _memory.end(), 0);
}

void Isp1763::resetHost() {
    _usbCommand = 0;
    _configured = false;
    _port = 0x2000;
    _connectChange = true; // the internal hub
    _atlDone = 0;
    _frameIndex = 0;
    setReg(AtlSkipMap, 0xffff);
    setReg(HcBufferStatus, 0);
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
    case UsbCmd:
        return static_cast<uint16_t>(_usbCommand);
    case UsbCmd + 2:
        return static_cast<uint16_t>(_usbCommand >> 16);
    case UsbSts:
        return (_usbCommand & 1) ? 0x0000 : 0x1000; // HCHalted while not running
    case ConfigFlag:
        return _configured ? 1 : 0;
    case PortSc1:
        return portStatus();
    case AtlDoneMap:
        return _atlDone;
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
    case FrIndex:
        // Microframes: the OS waits on it; it advances with every read here.
        _frameIndex = static_cast<uint16_t>((_frameIndex + 8) & 0x3fff);
        value = _frameIndex;
        break;
    case AtlDoneMap:
        processAtl();
        value = _atlDone;
        _atlDone = 0; // reading clears the done bits
        break;
    case HcInterrupt:
    case PortSc1:
        processAtl();
        value = offset == PortSc1 ? portStatus() : _hcInterrupt;
        break;
    case HcDataPort:
        value = _memory[(_memoryPointer >> 1) % _memory.size()];
        _memoryPointer = static_cast<uint16_t>(_memoryPointer + 2);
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
    case SwReset:
        // RESET_ALL (bit 0) and RESET_HC (bit 1) finish at once and read back 0;
        // the OS's print path polls bit 0 and fails with "Usb1763.c, 2134" when it
        // stays set. RESET_ATX (bit 3) is written 1, then 0. INTF_MODE (7..6) is
        // read only. The host controller itself is not modelled.
        setReg(SwReset, static_cast<uint16_t>(value & 0x0008));
        return;
    case Mode:
        if (value & modeSoftReset) {
            const bool vbus = _vbus;
            reset();
            _vbus = vbus;
        }
        setReg(Mode, static_cast<uint16_t>(value & ~modeSoftReset));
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
    case UsbCmd:
        if (value & 0x0002) { // HCRESET: resets the host controller and reads back 0
            resetHost();
            value = static_cast<uint16_t>(value & ~0x0002);
        }
        _usbCommand = (_usbCommand & 0xffff0000u) | value;
        processAtl();
        return;
    case UsbCmd + 2:
        _usbCommand = (_usbCommand & 0xffffu) | static_cast<uint32_t>(value) << 16;
        return;
    case ConfigFlag:
        _configured = value & 1;
        if (_configured) _port = static_cast<uint16_t>(_port & ~0x2000); // the port belongs to this controller
        else _port |= 0x2000;
        return;
    case PortSc1:
        writePortStatus(value);
        return;
    case HcBufferStatus:
    case AtlSkipMap:
    case AtlLastPtd:
        setReg(offset, value);
        processAtl();
        return;
    case Memory:
        setReg(offset, value);
        _memoryPointer = static_cast<uint16_t>(value & 0x7fff);
        return;
    case HcDataPort:
        _memory[(_memoryPointer >> 1) % _memory.size()] = value;
        _memoryPointer = static_cast<uint16_t>(_memoryPointer + 2);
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

// ------------------------------------------------------------- host side

void Isp1763::attachHostDevice(IUsbFunction *device) {
    _hub.attach(hostPort, device);
}

uint16_t Isp1763::portStatus() const {
    uint16_t value = static_cast<uint16_t>(_port & 0x3184); // PO, PP, PR, SUSP, PED
    if (!(_port & 0x1000)) return static_cast<uint16_t>(value & 0x3000); // no power: status reads 0
    value |= 0x0001 | 0x0800; // the internal hub: connected, D+ high (J before the high-speed chirp)
    if (_connectChange) value |= 0x0002;
    return value;
}

void Isp1763::writePortStatus(uint16_t value) {
    if (value & 0x0002) _connectChange = false; // CSC: write 1 to clear
    const bool wasReset = _port & 0x0100;
    // PO follows CONFIGFLAG; software sets PP, PR, SUSP and may clear PED.
    _port = static_cast<uint16_t>((_port & 0x2000) | (value & 0x1180) | (_port & value & 0x0004));
    if (value & 0x0100) _port = static_cast<uint16_t>(_port & ~0x0004); // in reset: disabled
    if (wasReset && !(value & 0x0100)) {
        _hub.busReset();
        _port |= 0x0004; // reset done: enabled
    }
}

uint32_t Isp1763::memoryDword(uint32_t cpuAddress) const {
    const size_t word = (cpuAddress >> 1) % _memory.size();
    return static_cast<uint32_t>(_memory[word]) | static_cast<uint32_t>(_memory[(word + 1) % _memory.size()]) << 16;
}

void Isp1763::setMemoryDword(uint32_t cpuAddress, uint32_t value) {
    const size_t word = (cpuAddress >> 1) % _memory.size();
    _memory[word] = static_cast<uint16_t>(value);
    _memory[(word + 1) % _memory.size()] = static_cast<uint16_t>(value >> 16);
}

// Payload bytes: the first byte in the low half of each word, as the peripheral side.
uint8_t Isp1763::memoryByte(uint32_t cpuAddress) const {
    const uint16_t word = _memory[(cpuAddress >> 1) % _memory.size()];
    return static_cast<uint8_t>((cpuAddress & 1) ? word >> 8 : word);
}

void Isp1763::setMemoryByte(uint32_t cpuAddress, uint8_t value) {
    uint16_t &word = _memory[(cpuAddress >> 1) % _memory.size()];
    word = (cpuAddress & 1) ? static_cast<uint16_t>((word & 0x00ff) | value << 8)
                            : static_cast<uint16_t>((word & 0xff00) | value);
}

// Runs every valid, active ATL PTD (CPU addresses C00h + 32 n) once: control
// and bulk transfers complete at once (or stay active on NAK). Fields from
// table 74/81: DW0 V (0), NrBytesToTransfer (17..3), MaxPacketLength (28..18),
// EndPt[0] (31); DW1 EndPt[3:1] (2..0), DeviceAddress (9..3), Token (11..10:
// OUT, IN, SETUP); DW2 DataStartAddress (23..8, (CPU - 400h) / 8); DW3
// NrBytesTransferred (14..0), DT (25), X (28), H (30), A (31).
void Isp1763::processAtl() {
    if (!(_usbCommand & 1) || !(reg(HcBufferStatus) & 1) || !(_port & 0x0004)) return;
    const uint16_t skip = reg(AtlSkipMap);
    uint16_t completed = 0;
    for (int n = 0; n < 16; ++n) {
        if (skip & (1u << n)) continue;
        const uint32_t base = 0x0c00 + 32 * static_cast<uint32_t>(n);
        uint32_t dw0 = memoryDword(base);
        const uint32_t dw1 = memoryDword(base + 4);
        const uint32_t dw2 = memoryDword(base + 8);
        uint32_t dw3 = memoryDword(base + 12);
        if (!(dw0 & 1) || !(dw3 & 0x80000000u)) continue;
        const uint32_t length = (dw0 >> 3) & 0x7fff;
        const uint32_t maxPacket = std::max<uint32_t>(1, (dw0 >> 18) & 0x7ff);
        const int endpointNumber = static_cast<int>(((dw1 & 7) << 1) | (dw0 >> 31));
        const uint8_t address = static_cast<uint8_t>((dw1 >> 3) & 0x7f);
        const int token = static_cast<int>((dw1 >> 10) & 3);
        const uint32_t data = ((dw2 >> 8) & 0xffff) * 8 + 0x400;
        using Result = IUsbFunction::Result;
        Result result = Result::Ack;
        uint32_t transferred = 0;
        IUsbFunction *target = address == _hub.address() ? static_cast<IUsbFunction *>(&_hub) : _hub.downstream(address);
        if (!target) {
            result = Result::Stall; // no such device: a transaction error below
        } else if (token == 2) {
            std::array<uint8_t, 8> packet{};
            for (uint32_t i = 0; i < 8; ++i) packet[i] = memoryByte(data + i);
            result = target->setup(packet);
            transferred = 8;
        } else if (token == 0) {
            std::vector<uint8_t> bytes;
            for (uint32_t i = 0; i < length; ++i) bytes.push_back(memoryByte(data + i));
            result = target->out(endpointNumber, bytes);
            transferred = result == Result::Ack ? length : 0;
        } else if (token == 1) {
            std::vector<uint8_t> bytes;
            result = target->in(endpointNumber, length, bytes);
            if (result == Result::Ack) {
                for (uint32_t i = 0; i < bytes.size(); ++i) setMemoryByte(data + i, bytes[i]);
                transferred = static_cast<uint32_t>(bytes.size());
            }
        }
        if (onHostTransfer) {
            static const char *const tokens[] = {"OUT", "IN", "SETUP", "PING"};
            char text[128];
            std::snprintf(text, sizeof text, "hc ptd %d %s dev %u ep %d len %u -> %s %u", n, tokens[token], address,
                          endpointNumber, length, result == Result::Ack ? "ack" : result == Result::Nak ? "nak" : "stall",
                          transferred);
            onHostTransfer(text);
        }
        if (result == Result::Nak) continue; // stays active, retried on the next scan
        const uint32_t packets = transferred ? (transferred + maxPacket - 1) / maxPacket : 1;
        if (packets & 1) dw3 ^= 1u << 25; // data toggle
        dw3 = (dw3 & ~0x80007fffu) | (transferred & 0x7fff);
        if (result == Result::Stall) dw3 |= target ? 1u << 30 : 1u << 28; // halt, or transaction error
        dw0 &= ~1u;
        setMemoryDword(base, dw0);
        setMemoryDword(base + 12, dw3);
        completed = static_cast<uint16_t>(completed | 1u << n);
    }
    if (!completed) return;
    _atlDone |= completed;
    const uint16_t orMask = reg(AtlIrqMaskOr);
    const uint16_t andMask = reg(AtlIrqMaskAnd);
    if ((completed & orMask) || (andMask && (_atlDone & andMask) == andMask)) _hcInterrupt |= 0x0100; // ATL_IRQ
}

} // namespace matneo
