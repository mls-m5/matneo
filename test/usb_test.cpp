#include "isp1763.h"
#include "mls-unit-test/unittest.h"
#include "usb_host.h"
#include "usb_neo_transport.h"
#include "usb_printer.h"
#include "usb_transfer.h"

#include <array>
#include <deque>
#include <vector>

namespace {
using namespace matneo;
using H = Isp1763::Handshake;

void selectEndpoint(Isp1763 &chip, uint8_t index) {
    chip.write8(Isp1763::EndpointIndex, index); // as the OS does: move.b to the even address
}

// Writes `data` as the TX packet of the selected endpoint (Buffer Length, then words).
void writePacket(Isp1763 &chip, const std::vector<uint8_t> &data) {
    chip.write16(Isp1763::BufferLength, static_cast<uint16_t>(data.size()));
    if (data.empty()) chip.write16(Isp1763::DataPort, 0);
    for (size_t i = 0; i < data.size(); i += 2) {
        const uint8_t high = i + 1 < data.size() ? data[i + 1] : 0;
        chip.write16(Isp1763::DataPort, static_cast<uint16_t>(data[i] | high << 8));
    }
}

std::vector<uint8_t> readPacket(Isp1763 &chip) {
    const uint16_t length = chip.read16(Isp1763::BufferLength);
    std::vector<uint8_t> data;
    for (uint16_t i = 0; i < length; i += 2) {
        const uint16_t word = chip.read16(Isp1763::DataPort);
        data.push_back(static_cast<uint8_t>(word));
        if (i + 1 < length) data.push_back(static_cast<uint8_t>(word >> 8));
    }
    return data;
}

// A tiny device firmware: answers GET_DESCRIPTOR (device, configuration) and
// no-data requests, echoes bulk OUT data on bulk IN, as the Neo's driver would.
struct FakeFirmware {
    Isp1763 &chip;
    std::vector<uint8_t> device{18, 1, 0x00, 0x01, 0, 0, 0, 64, 0x1e, 0x08, 0x01, 0xbd, 0, 1, 0, 0, 0, 1};
    std::vector<uint8_t> configuration{9,    2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4,    0, 0, 2, 0xff, 0,
                                       0,    0, 7,  5, 0x82, 2, 64, 0, 0, 7, 5, 0x01, 2, 64, 0,    0};
    void service() {
        const uint16_t pending = chip.read16(Isp1763::DcInterrupt);
        if (pending & Isp1763::IntEp0Setup) {
            chip.write16(Isp1763::DcInterrupt, Isp1763::IntEp0Setup);
            selectEndpoint(chip, 0x20);
            const auto setup = readPacket(chip);
            const uint16_t length = static_cast<uint16_t>(setup[6] | setup[7] << 8);
            if (setup[0] == 0x80 && setup[1] == 6) {
                auto data = setup[3] == 1 ? device : configuration;
                if (data.size() > length) data.resize(length);
                selectEndpoint(chip, 0x01);
                chip.write8(Isp1763::ControlFunction, 0x04); // DSEN
                writePacket(chip, data);
                chip.write8(Isp1763::ControlFunction, 0x02); // STATUS for the OUT status stage
            } else {
                selectEndpoint(chip, 0x01);
                chip.write8(Isp1763::ControlFunction, 0x02); // no data: STATUS
            }
        }
        if (pending & Isp1763::endpointInterrupt(1, false)) {
            chip.write16(Isp1763::DcInterrupt, static_cast<uint16_t>(Isp1763::endpointInterrupt(1, false)));
            selectEndpoint(chip, 0x02);
            auto data = readPacket(chip);
            for (auto &byte : data) byte = static_cast<uint8_t>(byte + 1);
            selectEndpoint(chip, 0x05);
            writePacket(chip, data);
        }
    }
};

// Answers each command block with the next scripted response; records what was sent.
class ScriptedNeo final : public INeoTransport {
public:
    std::vector<std::vector<uint8_t>> sent;
    std::deque<std::vector<uint8_t>> responses;

    void send(std::span<const uint8_t> data) override { sent.emplace_back(data.begin(), data.end()); }
    std::vector<uint8_t> receive(size_t, int) override {
        if (responses.empty()) return {};
        auto response = responses.front();
        responses.pop_front();
        return response;
    }
};

std::vector<uint8_t> response(uint8_t code) {
    auto block = neo::Block::command(code);
    block.sealChecksum();
    return {block.bytes.begin(), block.bytes.end()};
}

} // namespace

TEST_SUIT_BEGIN(Usb)

TEST_CASE("chip ID, write-1-to-clear interrupts and byte writes to one-byte registers") {
    Isp1763 chip;
    EXPECT_EQ(chip.read16(Isp1763::DcChipId), 0x6320);
    EXPECT_EQ(chip.read16(Isp1763::DcChipId + 2), 0x0017);
    chip.setVbus(true);
    EXPECT_EQ((chip.read16(Isp1763::Mode) & 0x0100), 0x0100); // VBUSSTAT
    EXPECT_EQ((chip.read16(Isp1763::DcInterrupt) & Isp1763::IntVbus), Isp1763::IntVbus);
    chip.write16(Isp1763::DcInterrupt, Isp1763::IntVbus);
    EXPECT_EQ(chip.read16(Isp1763::DcInterrupt), 0);
    selectEndpoint(chip, 0x05);
    EXPECT_EQ((chip.read16(Isp1763::EndpointIndex) & 0xff), 0x05);
    EXPECT_EQ(chip.read16(Isp1763::HcInterrupt), 0x0040);
}

TEST_CASE("SW Reset: RESET_ALL and RESET_HC read back 0 at once, RESET_ATX is kept") {
    // The OS's print path writes RESET_ALL and polls bit 0 (Usb1763.c error 2134 if it stays).
    Isp1763 chip;
    chip.write16(Isp1763::SwReset, 0x0001);
    EXPECT_EQ(chip.read16(Isp1763::SwReset), 0);
    chip.write16(Isp1763::SwReset, 0x000b);
    EXPECT_EQ(chip.read16(Isp1763::SwReset), 0x0008);
    chip.write16(Isp1763::SwReset, 0x0000);
    EXPECT_EQ(chip.read16(Isp1763::SwReset), 0);
}

TEST_CASE("soft connect through the OTG control register, INT pin needs GLINTENA") {
    Isp1763 chip;
    chip.setVbus(true);
    EXPECT_FALSE(chip.connected());
    chip.write16(Isp1763::OtgControlSet, 0x0081);
    chip.write16(Isp1763::OtgControlClear, 0x0006);
    EXPECT_TRUE(chip.connected());
    EXPECT_EQ(chip.read16(Isp1763::OtgControlSet), 0x8081);
    chip.write16(Isp1763::DcInterruptEnable, 0x0100);
    chip.setup({0x80, 6, 0, 1, 0, 0, 18, 0});
    EXPECT_FALSE(chip.interrupt());
    chip.write16(Isp1763::Mode, 0x0008); // GLINTENA
    EXPECT_TRUE(chip.interrupt());
    chip.write16(Isp1763::OtgControlClear, 0x0001);
    EXPECT_FALSE(chip.connected());
}

TEST_CASE("EP0: setup buffer, IN data with NAK until validated, status stages") {
    Isp1763 chip;
    chip.setup({0x80, 6, 0, 1, 0, 0, 18, 0});
    selectEndpoint(chip, 0x20);
    const auto setup = readPacket(chip);
    ASSERT_EQ(setup.size(), 8u);
    EXPECT_EQ(setup[0], 0x80);
    EXPECT_EQ(setup[6], 18);
    H handshake{};
    EXPECT_FALSE(chip.in(0, handshake).has_value());
    EXPECT_TRUE(handshake == H::Nak);
    selectEndpoint(chip, 0x01);
    writePacket(chip, {1, 2, 3});
    auto packet = chip.in(0, handshake);
    ASSERT_TRUE(packet.has_value());
    EXPECT_EQ(packet->size(), 3u);
    EXPECT_EQ((*packet)[2], 3);
    EXPECT_TRUE(chip.out(0, {}) == H::Nak); // status stage waits for STATUS
    chip.write8(Isp1763::ControlFunction, 0x02);
    EXPECT_TRUE(chip.out(0, {}) == H::Ack);
    // Buffer Length 0 plus a dummy write is a zero-length packet.
    selectEndpoint(chip, 0x01);
    writePacket(chip, {});
    packet = chip.in(0, handshake);
    ASSERT_TRUE(packet.has_value());
    EXPECT_EQ(packet->size(), 0u);
}

TEST_CASE("control write: data needs DSEN, status ACKed once the firmware read the data") {
    Isp1763 chip;
    chip.setup({0x21, 9, 0, 2, 0, 0, 1, 0});
    EXPECT_TRUE(chip.out(0, {0xe0}) == H::Nak); // no DSEN yet
    selectEndpoint(chip, 0x00);
    chip.write8(Isp1763::ControlFunction, 0x04);
    EXPECT_TRUE(chip.out(0, {0xe0}) == H::Ack);
    H handshake{};
    EXPECT_FALSE(chip.in(0, handshake).has_value()); // data not read yet
    selectEndpoint(chip, 0x00);
    const auto data = readPacket(chip);
    ASSERT_EQ(data.size(), 1u);
    EXPECT_EQ(data[0], 0xe0);
    const auto status = chip.in(0, handshake);
    ASSERT_TRUE(status.has_value());
    EXPECT_EQ(status->size(), 0u);
}

TEST_CASE("stalled endpoint answers STALL until the next SETUP") {
    Isp1763 chip;
    chip.setup({0x80, 6, 0, 3, 0, 0, 255, 0});
    selectEndpoint(chip, 0x01);
    chip.write8(Isp1763::ControlFunction, 0x01);
    H handshake{};
    EXPECT_FALSE(chip.in(0, handshake).has_value());
    EXPECT_TRUE(handshake == H::Stall);
    chip.setup({0x80, 6, 0, 1, 0, 0, 18, 0});
    chip.in(0, handshake);
    EXPECT_TRUE(handshake == H::Nak);
}

TEST_CASE("UsbHost enumerates a device and talks bulk through the chip") {
    Isp1763 chip;
    FakeFirmware firmware{chip};
    UsbHost host{chip, [&](double) { firmware.service(); }};
    chip.setVbus(true);
    chip.write16(Isp1763::OtgControlSet, 0x0081);
    selectEndpoint(chip, 0x02);
    chip.write16(Isp1763::EndpointMaxPacketSize, 64);
    selectEndpoint(chip, 0x05);
    chip.write16(Isp1763::EndpointMaxPacketSize, 64);
    EXPECT_TRUE(host.waitForConnect(0.1));
    const auto info = host.enumerate();
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->vendor, 0x081e);
    EXPECT_EQ(info->product, 0xbd01);
    EXPECT_EQ(info->interfaceClass, 0xff);
    ASSERT_EQ(info->endpoints.size(), 2u);
    UsbNeoTransport transport{host, *info};
    EXPECT_TRUE(transport.valid());
    const std::vector<uint8_t> message{1, 2, 3};
    transport.send(message);
    const auto reply = transport.receive(8, 100);
    ASSERT_EQ(reply.size(), 3u);
    EXPECT_EQ(reply[0], 2);
    EXPECT_EQ(reply[2], 4);
}

TEST_CASE("a bus reset ends a control write: no status packet without a new SETUP") {
    Isp1763 chip;
    chip.setup({0x21, 9, 0, 2, 0, 0, 1, 0});
    selectEndpoint(chip, 0x00);
    chip.write8(Isp1763::ControlFunction, 0x04); // DSEN
    EXPECT_TRUE(chip.out(0, {0xe0}) == H::Ack);
    chip.busReset(); // before the firmware read the data
    H handshake{};
    EXPECT_FALSE(chip.in(0, handshake).has_value());
    EXPECT_TRUE(handshake == H::Nak);
}

TEST_CASE("UsbHost refuses a configuration descriptor shorter than its header") {
    Isp1763 chip;
    FakeFirmware firmware{chip};
    firmware.configuration[2] = 4; // wTotalLength 4: the full read returns 4 bytes
    UsbHost host{chip, [&](double) { firmware.service(); }};
    chip.setVbus(true);
    chip.write16(Isp1763::OtgControlSet, 0x0081);
    EXPECT_TRUE(host.waitForConnect(0.1));
    EXPECT_FALSE(host.enumerate().has_value());
}

TEST_CASE("UsbHost refuses packet sizes of 0 instead of looping") {
    Isp1763 chip;
    FakeFirmware firmware{chip};
    firmware.configuration[22] = 0; // the bulk IN endpoint's wMaxPacketSize
    UsbHost host{chip, [&](double) { firmware.service(); }};
    chip.setVbus(true);
    chip.write16(Isp1763::OtgControlSet, 0x0081);
    EXPECT_TRUE(host.waitForConnect(0.1));
    EXPECT_FALSE(host.enumerate().has_value());
    firmware.configuration[22] = 64;
    firmware.device[7] = 0; // bMaxPacketSize0
    EXPECT_FALSE(host.enumerate().has_value());
    EXPECT_FALSE(host.bulkOut(1, {1, 2, 3}, 0, 0.01));
    // A transport over an endpoint without a packet size has no endpoint.
    UsbDeviceInfo device;
    device.endpoints = {{0x82, 2, 0}, {0x01, 2, 64}};
    UsbNeoTransport transport{host, device};
    EXPECT_FALSE(transport.valid());
}

TEST_CASE("HID usages to text") {
    EXPECT_EQ(usb::hidUsageToText(0x04, false), "a");
    EXPECT_EQ(usb::hidUsageToText(0x04, true), "A");
    EXPECT_EQ(usb::hidUsageToText(0x27, false), "0");
    EXPECT_EQ(usb::hidUsageToText(0x2c, false), " ");
    EXPECT_EQ(usb::hidUsageToText(0x28, false), "\n");
    EXPECT_EQ(usb::hidUsageToText(0xe0, false), "");
}

TEST_CASE("HID text capture: new keys count, held keys and releases do not") {
    usb::HidTextCapture capture;
    capture.feed({0, 0, 0x0b, 0, 0, 0, 0, 0}); // h
    capture.feed({0, 0, 0x0b, 0, 0, 0, 0, 0}); // still held
    capture.feed({0, 0, 0, 0, 0, 0, 0, 0});    // released
    capture.feed({0x02, 0, 0x0b, 0, 0, 0, 0, 0}); // Shift + h
    capture.feed({0, 0, 0x2c, 0x1e, 0, 0, 0, 0}); // space and 1 together
    capture.feed({0, 0, 0, 0, 0, 0, 0, 0});
    capture.feed({0, 0, 0x0b, 0, 0, 0, 0, 0}); // h again after a release
    EXPECT_EQ(capture.text(), "hH 1h");
    EXPECT_EQ(capture.take(), "hH 1h");
    EXPECT_EQ(capture.text(), "");
}

TEST_CASE("export file names") {
    usb::TextFile file{0xa000, 2, "File 2/x:y", ""};
    EXPECT_EQ(usb::exportFileName(file), "alphaword-2-File 2_x_y.txt");
    file.applet = usb::appletMatneoEdit;
    EXPECT_EQ(usb::exportFileName(file), "matneo-edit-2-File 2_x_y.txt");
}

TEST_CASE("applet install: begin, per 1 KiB block write and program, finalize (NEO Manager's sequence)") {
    // A 0x500-byte applet image: header with size, RAM 0x100 + file space 0x20000, footer.
    std::vector<uint8_t> image(0x500, 0);
    const auto put32 = [&](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i) image[at + i] = static_cast<uint8_t>(value >> (24 - 8 * i));
    };
    put32(0, 0xc0ffeead);
    put32(4, 0x500);
    put32(8, 0x100);
    put32(0x80, 0x20000);
    put32(0x4fc, 0xcafefeed);
    ScriptedNeo neo;
    for (uint8_t code : {0x46, 0x42, 0x43, 0x47, 0x42, 0x43, 0x47, 0x48}) neo.responses.push_back(response(code));
    NeoProtocol protocol{neo};
    protocol.installApplet(image);
    ASSERT_EQ(neo.sent.size(), 8u);
    // 06: size 0x500 with memory bits 16..23 (0x02) in the top byte, memory low 16 bits 0x0100.
    EXPECT_EQ(neo.sent[0][0], 0x06);
    EXPECT_EQ(neo.sent[0][1], 0x02);
    EXPECT_EQ(neo.sent[0][3], 0x05);
    EXPECT_EQ(neo.sent[0][5], 0x01);
    EXPECT_EQ(neo.sent[0][6], 0x00);
    EXPECT_EQ(neo.sent[1][0], 0x02); // block write 0x400
    EXPECT_EQ(neo.sent[1][3], 0x04);
    EXPECT_EQ(neo.sent[2].size(), 0x400u);
    EXPECT_EQ(neo.sent[3][0], 0x0b); // program
    EXPECT_EQ(neo.sent[4][0], 0x02); // last block 0x100
    EXPECT_EQ(neo.sent[5].size(), 0x100u);
    EXPECT_EQ(neo.sent[6][0], 0x0b);
    EXPECT_EQ(neo.sent[7][0], 0x07); // finalize
}

TEST_CASE("applet install refuses images without header or footer") {
    ScriptedNeo neo;
    NeoProtocol protocol{neo};
    std::vector<uint8_t> image(0x200, 0);
    EXPECT_THROW(protocol.installApplet(image), NeoProtocolError);
    EXPECT_TRUE(neo.sent.empty());
}

TEST_CASE("printer: GET_DEVICE_ID, bulk OUT data and the text in PCL") {
    UsbPrinter printer{"MFG:Test;CMD:PCL;"};
    std::vector<uint8_t> data;
    EXPECT_TRUE(printer.setup({0xa1, 0x00, 0, 0, 0, 0, 0xff, 0x03}) == IUsbFunction::Result::Ack);
    EXPECT_TRUE(printer.in(0, 64, data) == IUsbFunction::Result::Ack);
    EXPECT_EQ(data.size(), 19u); // 2-byte big-endian length + 17 characters
    EXPECT_EQ(data[1], 19);
    EXPECT_EQ(std::string(data.begin() + 2, data.end()), "MFG:Test;CMD:PCL;");
    const std::string job = "\x1b" "E\x1b&k3G\x1b(12Uhej\rdu\r\x1b&l0H\x1b" "E";
    printer.out(1, std::vector<uint8_t>(job.begin(), job.end()));
    EXPECT_EQ(printableText(printer.received()), "hej\ndu\n");
}

TEST_CASE("internal hub: port power, a device on port 2, reset enables it") {
    UsbHub hub;
    UsbPrinter printer;
    hub.attach(2, &printer);
    std::vector<uint8_t> data;
    hub.setup({0x23, 0x03, 0x08, 0, 2, 0, 0, 0}); // SET_FEATURE PORT_POWER, port 2
    hub.setup({0xa3, 0x00, 0, 0, 2, 0, 4, 0});    // GET_STATUS port 2
    hub.in(0, 4, data);
    EXPECT_EQ(data[0], 0x01); // connected
    EXPECT_EQ(data[1], 0x01); // powered
    EXPECT_EQ(data[2], 0x01); // C_PORT_CONNECTION
    EXPECT_TRUE(hub.downstream(0) == nullptr);   // not enabled yet
    hub.setup({0x23, 0x03, 0x04, 0, 2, 0, 0, 0}); // PORT_RESET
    EXPECT_TRUE(hub.downstream(0) == &printer);
    EXPECT_TRUE(hub.in(1, 1, data) == IUsbFunction::Result::Ack); // status change bitmap
    EXPECT_EQ(data[0], 0x04);                                     // port 2
}

TEST_CASE("host controller: a SETUP PTD to the internal hub runs and reports done") {
    Isp1763 chip;
    const auto writeMemory = [&](uint16_t address, std::initializer_list<uint16_t> words) {
        chip.write16(Isp1763::Memory, address);
        for (auto word : words) chip.write16(Isp1763::HcDataPort, word);
    };
    chip.write16(Isp1763::ConfigFlag, 1);
    chip.write16(Isp1763::PortSc1, 0x1000);              // port power
    EXPECT_EQ(chip.read16(Isp1763::PortSc1), 0x1803);   // the hub: connected, change, J
    chip.write16(Isp1763::PortSc1, 0x1100);              // reset ...
    chip.write16(Isp1763::PortSc1, 0x1000);              // ... done: enabled
    EXPECT_EQ((chip.read16(Isp1763::PortSc1) & 0x0004), 0x0004);
    // GET_DESCRIPTOR(device, 18) at payload 1000h, PTD 0 at C00h.
    writeMemory(0x1000, {0x0680, 0x0100, 0x0000, 0x0012});
    const uint32_t dw0 = 1u | 8u << 3 | 64u << 18;  // valid, 8 bytes, max packet 64
    const uint32_t dw1 = 2u << 10;                  // SETUP, address 0, endpoint 0
    const uint32_t dw2 = ((0x1000 - 0x400) / 8) << 8;
    const uint32_t dw3 = 0x80000000u;               // active
    writeMemory(0x0c00, {static_cast<uint16_t>(dw0), static_cast<uint16_t>(dw0 >> 16), static_cast<uint16_t>(dw1),
                         static_cast<uint16_t>(dw1 >> 16), static_cast<uint16_t>(dw2), static_cast<uint16_t>(dw2 >> 16),
                         static_cast<uint16_t>(dw3), static_cast<uint16_t>(dw3 >> 16)});
    chip.write16(Isp1763::AtlIrqMaskOr, 0x0001);
    chip.write16(Isp1763::HcInterruptEnable, 0x0100);
    chip.write16(Isp1763::UsbCmd, 0x0001);              // run
    chip.write16(Isp1763::HcBufferStatus, 0x0001);      // ATL filled
    chip.write16(Isp1763::AtlSkipMap, 0xfffe);          // PTD 0 scheduled
    EXPECT_TRUE(chip.interrupt());
    EXPECT_EQ((chip.read16(Isp1763::HcInterrupt) & 0x0100), 0x0100);
    EXPECT_EQ(chip.read16(Isp1763::AtlDoneMap), 0x0001);
    chip.write16(Isp1763::Memory, 0x0c00);
    EXPECT_EQ((chip.read16(Isp1763::HcDataPort) & 1), 0); // V cleared
    chip.write16(Isp1763::Memory, 0x0c0c);
    EXPECT_EQ(chip.read16(Isp1763::HcDataPort), 8);       // NrBytesTransferred
    EXPECT_EQ((chip.read16(Isp1763::HcDataPort) & 0x8000), 0); // A cleared
}

TEST_SUIT_END
