#pragma once

// NXP/ST ISP1763A USB controller as the Neo uses it: the peripheral (device)
// controller that makes the Neo a USB keyboard or a bulk device for NEO
// Manager. Registers are 16-bit, memory-mapped at $02000000 + register; a
// 32-bit register is two words, low word first. Source: ISP1763A datasheet
// Rev. 04 (/pis/tools/docs/ISP1763A.txt), sections 11 (peripheral) and 10
// (host, only what the Neo OS reads). See docs/usb.md.
//
// The host side is not electrical: a UsbHost (usb_host.h) calls the
// "upstream" functions below (bus reset, SETUP, IN and OUT transactions)
// and the chip answers with ACK, NAK or STALL as the firmware has set it up.
//
// The chip's own host controller (the Neo's USB-A port, used by Print) is
// modelled as far as the OS's printer driver needs it: the EHCI-like port
// and command registers, the 24 KiB memory behind the Memory/Data Port
// registers and the ATL (bulk and control) transfer descriptors, run at once
// against an IUsbFunction on the root port (section 10; docs/usb.md).

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include "usb_hub.h"

#include <vector>

namespace matneo {

class Isp1763 {
public:
    static constexpr uint32_t chipId = 0x00176320;

    // Peripheral (DC) registers.
    enum Register : uint16_t {
        Address = 0x00,
        EndpointMaxPacketSize = 0x04,
        EndpointType = 0x08,
        Mode = 0x0c,
        InterruptConfiguration = 0x10,
        DcInterruptEnable = 0x14,
        DcInterrupt = 0x18,
        BufferLength = 0x1c,
        DcBufferStatus = 0x1e,
        DataPort = 0x20,
        ControlFunction = 0x28,
        EndpointIndex = 0x2c,
        DcChipId = 0x70,
        FrameNumber = 0x74,
        Scratch = 0x78,
        Unlock = 0x7c,
        UsbCmd = 0x8c,
        UsbSts = 0x90,
        FrIndex = 0x98,
        ConfigFlag = 0x9c,
        PortSc1 = 0xa0,
        AtlDoneMap = 0xb0,
        AtlSkipMap = 0xb2,
        AtlLastPtd = 0xb4,
        HwModeControl = 0xb6,
        SwReset = 0xb8,
        HcBufferStatus = 0xba,
        Memory = 0xc4,
        HcDataPort = 0xc6,
        AtlIrqMaskOr = 0xdc,
        AtlIrqMaskAnd = 0xe2,
        HcInterrupt = 0xd4,
        HcInterruptEnable = 0xd6,
        OtgControlSet = 0xe4,
        OtgControlClear = 0xe6,
        OtgStatus = 0xe8,
    };

    // DcInterrupt bits.
    enum : uint32_t {
        IntBusReset = 1u << 0,
        IntSof = 1u << 1,
        IntPseudoSof = 1u << 2,
        IntSuspend = 1u << 3,
        IntResume = 1u << 4,
        IntHighSpeed = 1u << 5,
        IntVbus = 1u << 7,
        IntEp0Setup = 1u << 8,
        IntEp0Rx = 1u << 10,
        IntEp0Tx = 1u << 11,
    };
    static uint32_t endpointInterrupt(int endpoint, bool in) {
        return 1u << (10 + 2 * endpoint + (in ? 1 : 0));
    }

    enum class Handshake { Ack, Nak, Stall };

    // Called with a description of every register access when set (debugging).
    std::function<void(const std::string &)> onAccess;

    Isp1763();
    void reset();

    // CPU side (offset from $02000000).
    uint16_t read16(uint32_t offset);
    void write16(uint32_t offset, uint16_t value);
    uint8_t read8(uint32_t offset);
    void write8(uint32_t offset, uint8_t value);
    uint16_t peek16(uint32_t offset) const;

    // The INT pin: DcInterrupt & DcInterruptEnable with GLINTENA, or a host
    // controller interrupt.
    bool interrupt() const;

    // ---- upstream (the USB cable) ----
    // VBUS present: the cable is plugged into a powered host port.
    void setVbus(bool present);
    bool vbus() const { return _vbus; }
    // The device is enabled (DEVEN) and connected: VBUS present, the port given to
    // the peripheral controller and its D+ pull-up on (OTG control bits 7 and 0).
    bool deviceEnabled() const;
    bool connected() const;
    uint8_t deviceAddress() const;
    void busReset();
    // A SETUP packet to EP0: always ACKed by the chip (8 bytes into the setup buffer).
    void setup(const std::array<uint8_t, 8> &packet);
    // IN token on an endpoint: the packet, or nullopt for NAK. Stall shows in `handshake`.
    std::optional<std::vector<uint8_t>> in(int endpoint, Handshake &handshake);
    // OUT token with data: ACK when the RX buffer was free.
    Handshake out(int endpoint, const std::vector<uint8_t> &data);
    // Start of frame (every 1 ms on full speed).
    void startOfFrame();

    // ---- host side: the internal hub on the root port; a device on its
    // port 2, the Neo's USB-A socket (nullptr = nothing plugged in) ----
    static constexpr int hostPort = 2;
    void attachHostDevice(IUsbFunction *device);
    UsbHub &internalHub() { return _hub; }
    // One line per executed transfer descriptor when set (debugging).
    std::function<void(const std::string &)> onHostTransfer;

private:
    struct Buffer {
        std::vector<uint8_t> data;
        bool full = false;  // RX: holds a packet for the CPU; TX: validated for the host
        size_t position = 0; // CPU read/write position
    };
    struct Endpoint {
        uint16_t maxPacketSize = 0;
        uint16_t type = 0;
        bool stalled = false;
        Buffer buffer;          // RX for OUT endpoints, TX for IN endpoints
        uint16_t length = 0;    // Buffer Length: packet size (TX written, RX received)
    };

    uint16_t reg(uint32_t offset) const { return _registers[(offset & 0xfe) >> 1]; }
    void setReg(uint32_t offset, uint16_t value) { _registers[(offset & 0xfe) >> 1] = value; }
    uint32_t dcInterrupt() const;
    void raise(uint32_t bits);
    int indexedEndpoint() const;   // 0..7
    bool indexedIn() const;        // DIR bit
    bool indexedSetup() const;     // EP0SETUP bit
    Buffer &indexedBuffer();
    uint16_t indexedMaxPacket() const;
    void note(const char *what, uint32_t offset, uint32_t value);

    Endpoint &endpoint(int index, bool in) { return _endpoints[static_cast<size_t>(index * 2 + (in ? 1 : 0))]; }

    void resetHost();
    uint16_t portStatus() const;
    void writePortStatus(uint16_t value);
    void processAtl();
    uint32_t memoryDword(uint32_t cpuAddress) const;
    void setMemoryDword(uint32_t cpuAddress, uint32_t value);
    uint8_t memoryByte(uint32_t cpuAddress) const;
    void setMemoryByte(uint32_t cpuAddress, uint8_t value);

    std::array<uint16_t, 128> _registers{};
    std::array<Endpoint, 16> _endpoints{}; // index * 2 + (IN ? 1 : 0)
    uint32_t _dcInterrupt = 0;
    uint16_t _otgControl = 0x8086;
    uint16_t _hcInterrupt = 0x0040;
    bool _statusStage = false; // STATUS bit of EP0
    bool _dataStage = false;   // DSEN bit of EP0
    bool _controlWrite = false; // a control OUT data packet arrived since the last SETUP
    Buffer _setupBuffer;
    bool _vbus = false;

    // Host controller.
    std::vector<uint16_t> _memory = std::vector<uint16_t>(0x3000); // CPU addresses 0..5FFFh as words
    uint16_t _memoryPointer = 0;
    uint32_t _usbCommand = 0;
    bool _configured = false;     // CONFIGFLAG CF
    uint16_t _port = 0x2000;      // PORTSC1 bits kept by software: PO, PP, PR, SUSP, PED
    bool _connectChange = false;  // CSC
    uint16_t _atlDone = 0;
    uint16_t _frameIndex = 0;
    UsbHub _hub; // always on the root port (datasheet 8.9.1)
};

} // namespace matneo
