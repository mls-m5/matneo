#include "mls-unit-test/unittest.h"
#include "neo_protocol.h"

#include <deque>
#include <map>
#include <string>
#include <vector>

namespace {
using namespace matneo;
using namespace matneo::neo;

// A Neo in direct mode with AlphaWord files, answering like the firmware.
class FakeNeo final : public INeoTransport {
public:
    std::map<int, std::vector<uint8_t>> files;

    void send(std::span<const uint8_t> data) override {
        if (_pendingWrite) {
            _written.insert(_written.end(), data.begin(), data.end());
            if (_written.size() >= _pendingWrite) {
                _pendingWrite = 0;
                reply(Block::command(0x43));
            }
            return;
        }
        if (data.size() == 1 && data[0] == 0x01) {
            _out.push_back(0x02);
            _out.push_back(0x30);
            return;
        }
        const std::string text(data.begin(), data.end());
        if (text.rfind("?Swtch", 0) == 0) {
            for (char c : std::string{"Switched"}) _out.push_back(static_cast<uint8_t>(c));
            return;
        }
        if (data.size() == 8 && data[0] == '?') return; // reset
        Block request;
        std::copy(data.begin(), data.end(), request.bytes.begin());
        if (!request.checksumValid()) {
            reply(Block::command(0x8f));
            return;
        }
        handle(request);
    }

    std::vector<uint8_t> receive(size_t length, int) override {
        std::vector<uint8_t> data;
        while (!_out.empty() && data.size() < length && data.size() < 8) {
            data.push_back(_out.front());
            _out.pop_front();
        }
        return data;
    }

private:
    void reply(const Block &block) { _out.insert(_out.end(), block.bytes.begin(), block.bytes.end()); }
    void replyData(uint8_t code, const std::vector<uint8_t> &data) {
        reply(Block::command(code).argument(1, 4, static_cast<uint32_t>(data.size())).argument(5, 2, dataChecksum(data)));
        _out.insert(_out.end(), data.begin(), data.end());
    }

    void handle(const Block &request) {
        switch (request.code()) {
        case 0x13: { // file attributes
            const int index = static_cast<int>(request.argument(4, 1));
            if (!files.count(index)) {
                reply(Block::command(0x90));
                return;
            }
            std::vector<uint8_t> attributes(40);
            const std::string name = "File " + std::to_string(index);
            std::copy(name.begin(), name.end(), attributes.begin());
            attributes[0x1f] = static_cast<uint8_t>(files[index].size());
            attributes[0x25] = index == 1 ? 0x2d : 0x2c;
            replyData(0x5a, attributes);
            return;
        }
        case 0x12: // read file
            _reading = files[static_cast<int>(request.argument(4, 1))];
            reply(Block::command(0x53).argument(1, 4, static_cast<uint32_t>(_reading.size())));
            return;
        case 0x10: { // block read, 4 bytes at a time to test the loop
            if (_reading.empty()) {
                reply(Block::command(0x4e));
                return;
            }
            const size_t n = std::min<size_t>(4, _reading.size());
            replyData(0x4d, {_reading.begin(), _reading.begin() + static_cast<long>(n)});
            _reading.erase(_reading.begin(), _reading.begin() + static_cast<long>(n));
            return;
        }
        case 0x14: // write file
            _writeIndex = static_cast<int>(request.argument(1, 1));
            _written.clear();
            reply(Block::command(0x50));
            return;
        case 0x02: // block write
            _pendingWrite = request.argument(1, 4);
            reply(Block::command(0x42));
            return;
        case 0x15:
            files[_writeIndex] = _written;
            reply(Block::command(0x51));
            return;
        default:
            reply(Block::command(0x8f));
        }
    }

    std::deque<uint8_t> _out;
    std::vector<uint8_t> _reading;
    std::vector<uint8_t> _written;
    size_t _pendingWrite = 0;
    int _writeIndex = 0;
};

} // namespace

TEST_SUIT_BEGIN(NeoProtocol)

TEST_CASE("command blocks carry big-endian arguments and a checksum") {
    const auto block = Block::command(0x12).argument(1, 3, 0x012345).argument(4, 1, 2).argument(5, 2, 0xa000);
    EXPECT_EQ(block.bytes[1], 0x01);
    EXPECT_EQ(block.bytes[3], 0x45);
    EXPECT_EQ(block.bytes[5], 0xa0);
    EXPECT_EQ(block.bytes[7], static_cast<uint8_t>(0x12 + 0x01 + 0x23 + 0x45 + 0x02 + 0xa0));
    EXPECT_TRUE(block.checksumValid());
    EXPECT_EQ(block.argument(1, 3), 0x012345u);
}

TEST_CASE("session, file list and file read") {
    FakeNeo neo;
    neo.files[1] = {'h', 'e', 'j', 0x0d, 0xe5, 0xe4, 0xf6, '!', 0x81};
    neo.files[2] = {'x'};
    NeoProtocol protocol{neo};
    EXPECT_EQ(protocol.hello(), 0x0230);
    protocol.reset();
    protocol.switchApplet(appletAlphaWord);
    const auto files = protocol.listFiles(appletAlphaWord);
    EXPECT_EQ(files.size(), 2u);
    EXPECT_EQ(files[0].name, "File 1");
    EXPECT_EQ(files[0].space, 1);
    EXPECT_EQ(files[1].space, 2);
    const auto data = protocol.readFile(appletAlphaWord, files[0]);
    EXPECT_EQ(data.size(), 9u);
    EXPECT_EQ(neoTextToUtf8(data), "hej\nåäö! ");
}

TEST_CASE("file write sends the data in blocks") {
    FakeNeo neo;
    NeoProtocol protocol{neo};
    const auto text = utf8ToNeoText("Hälsningar\nfrån matneo");
    protocol.writeFile(appletAlphaWord, 3, text);
    EXPECT_TRUE(neo.files[3] == text);
    EXPECT_EQ(neoTextToUtf8(neo.files[3]), "Hälsningar\nfrån matneo");
}

TEST_CASE("text conversion handles the Neo's special codes") {
    // AD is a line-breaking hyphen, 8D a line-breaking tab, 8F an invisible break.
    const std::vector<uint8_t> neoText{'a', 0xad, 'b', 0x8d, 'c', 0x8f, 0x80};
    EXPECT_EQ(neoTextToUtf8(neoText), "a-b\tc€");
}

TEST_CASE("a typed degree sign is a raw B0; B0 x B0 is an escape") {
    // AlphaWord on OS 3.14 stores a typed "a°bc" as 61 B0 62 63 (the bytes
    // read over USB in matneo) and shows B0 A3 B0 as "£".
    EXPECT_EQ(neoTextToUtf8(std::vector<uint8_t>{'a', 0xb0, 'b', 'c'}), "a°bc");
    EXPECT_EQ(neoTextToUtf8(std::vector<uint8_t>{'a', 0xb0, 0xa3, 0xb0, 'b'}), "a£b");
    EXPECT_EQ(neoTextToUtf8(std::vector<uint8_t>{0xb0}), "°");
    // Written as the escape, so "°C°" cannot be misread.
    const auto written = utf8ToNeoText("°C°");
    EXPECT_TRUE(written == (std::vector<uint8_t>{0xb0, 0xb0, 0xb0, 'C', 0xb0, 0xb0, 0xb0}));
    EXPECT_EQ(neoTextToUtf8(written), "°C°");
    EXPECT_EQ(neoTextToUtf8(utf8ToNeoText("£§ 20°")), "£§ 20°");
}

TEST_SUIT_END
