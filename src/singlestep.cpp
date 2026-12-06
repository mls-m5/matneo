#include "singlestep.h"

#include "inflate.h"

#include <cstdio>
#include <stdexcept>
#include <unordered_map>

namespace matneo::singlestep {
namespace {

[[noreturn]] void fail(const std::string &message) { throw std::invalid_argument(message); }

// ------------------------------------------------------------------ JSON

// Just enough JSON for the test files: objects, arrays, non-negative integers
// and strings without escapes that matter (names are only displayed).
class JsonReader {
public:
    explicit JsonReader(std::string_view text) : _text(text) {}

    void skipSpace() {
        while (_pos < _text.size() && (_text[_pos] == ' ' || _text[_pos] == '\n' || _text[_pos] == '\r' ||
                                       _text[_pos] == '\t'))
            ++_pos;
    }
    char peek() {
        skipSpace();
        if (_pos >= _text.size()) fail("JSON ends early");
        return _text[_pos];
    }
    void expect(char c) {
        if (peek() != c) fail(std::string("JSON: expected '") + c + "' at offset " + std::to_string(_pos));
        ++_pos;
    }
    // After an element: true when another one follows (consumes the comma).
    bool more(char close) {
        const char c = peek();
        ++_pos;
        if (c == ',') return true;
        if (c != close) fail("JSON: unexpected character at offset " + std::to_string(_pos - 1));
        return false;
    }
    bool empty(char close) {
        if (peek() == close) {
            ++_pos;
            return true;
        }
        return false;
    }
    std::string string() {
        expect('"');
        std::string out;
        while (_pos < _text.size() && _text[_pos] != '"') {
            if (_text[_pos] == '\\') ++_pos;
            if (_pos < _text.size()) out += _text[_pos++];
        }
        expect('"');
        return out;
    }
    int64_t number() {
        skipSpace();
        bool negative = false;
        if (_pos < _text.size() && _text[_pos] == '-') {
            negative = true;
            ++_pos;
        }
        if (_pos >= _text.size() || _text[_pos] < '0' || _text[_pos] > '9') fail("JSON: number expected");
        int64_t value = 0;
        while (_pos < _text.size() && _text[_pos] >= '0' && _text[_pos] <= '9') value = value * 10 + (_text[_pos++] - '0');
        return negative ? -value : value;
    }
    void skipValue() {
        const char c = peek();
        if (c == '"') {
            string();
        }
        else if (c == '[' || c == '{') {
            const char close = c == '[' ? ']' : '}';
            ++_pos;
            if (empty(close)) return;
            do {
                if (c == '{') {
                    string();
                    expect(':');
                }
                skipValue();
            } while (more(close));
        }
        else if (c == '-' || (c >= '0' && c <= '9')) {
            number();
        }
        else { // true, false, null
            while (_pos < _text.size() && _text[_pos] >= 'a' && _text[_pos] <= 'z') ++_pos;
        }
    }

private:
    std::string_view _text;
    std::size_t _pos = 0;
};

CpuState parseState(JsonReader &in) {
    CpuState state;
    uint32_t usp = 0;
    uint32_t ssp = 0;
    in.expect('{');
    if (in.empty('}')) return state;
    do {
        const std::string key = in.string();
        in.expect(':');
        if (key.size() == 2 && (key[0] == 'd' || key[0] == 'a') && key[1] >= '0' && key[1] <= '7') {
            const auto value = static_cast<uint32_t>(in.number());
            (key[0] == 'd' ? state.registers.d : state.registers.a)[key[1] - '0'] = value;
        }
        else if (key == "usp") usp = static_cast<uint32_t>(in.number());
        else if (key == "ssp") ssp = static_cast<uint32_t>(in.number());
        else if (key == "sr") state.registers.sr = static_cast<uint16_t>(in.number());
        else if (key == "pc") state.registers.pc = static_cast<uint32_t>(in.number());
        else if (key == "prefetch") {
            in.expect('[');
            int i = 0;
            if (!in.empty(']')) {
                do {
                    const auto value = static_cast<uint16_t>(in.number());
                    if (i < 2) state.prefetch[i] = value;
                    ++i;
                } while (in.more(']'));
            }
        }
        else if (key == "ram") {
            in.expect('[');
            if (!in.empty(']')) {
                do {
                    in.expect('[');
                    const auto address = static_cast<uint32_t>(in.number());
                    in.expect(',');
                    const auto value = static_cast<uint8_t>(in.number());
                    in.expect(']');
                    state.ram.emplace_back(address, value);
                } while (in.more(']'));
            }
        }
        else in.skipValue();
    } while (in.more('}'));
    state.registers.usp = usp;
    state.registers.ssp = ssp;
    state.registers.a[7] = (state.registers.sr & cpu::srSupervisor) ? ssp : usp;
    return state;
}

// ------------------------------------------------------------------ bus

class SparseBus final : public ICpuBus {
public:
    static constexpr uint32_t addressMask = 0xffffff;

    uint8_t read8(uint32_t address) override {
        const auto it = _bytes.find(address & addressMask);
        return it == _bytes.end() ? 0 : it->second;
    }
    uint16_t read16(uint32_t address) override {
        return static_cast<uint16_t>(read8(address) << 8 | read8(address + 1));
    }
    void write8(uint32_t address, uint8_t value) override { _bytes[address & addressMask] = value; }
    void write16(uint32_t address, uint16_t value) override {
        write8(address, static_cast<uint8_t>(value >> 8));
        write8(address + 1, static_cast<uint8_t>(value));
    }

private:
    std::unordered_map<uint32_t, uint8_t> _bytes;
};

std::string hex(uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%x", value);
    return buffer;
}

void compare(std::string &message, const char *name, uint32_t actual, uint32_t expected) {
    if (actual == expected) return;
    message.append(name).append("=").append(hex(actual)).append(" (expected ").append(hex(expected)).append(") ");
}

} // namespace

std::string gunzip(std::string_view data) {
    if (data.size() < 18 || static_cast<uint8_t>(data[0]) != 0x1f || static_cast<uint8_t>(data[1]) != 0x8b ||
        data[2] != 8)
        fail("not a gzip file");
    const auto flags = static_cast<uint8_t>(data[3]);
    std::size_t pos = 10;
    if (flags & 4) { // FEXTRA
        if (pos + 2 > data.size()) fail("gzip header ends early");
        pos += 2 + (static_cast<uint8_t>(data[pos]) | static_cast<uint8_t>(data[pos + 1]) << 8);
    }
    for (int bit : {8, 16}) { // FNAME, FCOMMENT: zero terminated
        if (!(flags & bit)) continue;
        while (pos < data.size() && data[pos] != 0) ++pos;
        ++pos;
    }
    if (flags & 2) pos += 2; // FHCRC
    if (pos >= data.size()) fail("gzip header ends early");
    return inflateRaw(data.substr(pos), std::size_t{1} << 30);
}

std::vector<Test> parseTests(std::string_view json) {
    JsonReader in(json);
    std::vector<Test> tests;
    in.expect('[');
    if (in.empty(']')) return tests;
    do {
        Test test;
        in.expect('{');
        if (!in.empty('}')) {
            do {
                const std::string key = in.string();
                in.expect(':');
                if (key == "name") test.name = in.string();
                else if (key == "initial") test.initial = parseState(in);
                else if (key == "final") test.final = parseState(in);
                else if (key == "length") test.length = static_cast<int>(in.number());
                else in.skipValue();
            } while (in.more('}'));
        }
        tests.push_back(std::move(test));
    } while (in.more(']'));
    return tests;
}

Result runTest(const Test &test) {
    SparseBus bus;
    for (const auto &[address, value] : test.initial.ram) bus.write8(address, value);
    // The prefetch queue holds the opcode and the word after it; this core
    // fetches from memory, so the queue goes to memory at pc and pc + 2.
    bus.write16(test.initial.registers.pc, test.initial.prefetch[0]);
    bus.write16(test.initial.registers.pc + 2, test.initial.prefetch[1]);

    Cpu cpu{bus};
    cpu.setRegisters(test.initial.registers);
    Result result;
    result.cycles = cpu.step();
    result.cyclesPassed = result.cycles == test.length;

    const CpuRegisters actual = cpu.registers();
    const CpuRegisters &expected = test.final.registers;
    std::string &message = result.message;
    static const char *const dNames[] = {"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"};
    static const char *const aNames[] = {"a0", "a1", "a2", "a3", "a4", "a5", "a6"};
    for (int i = 0; i < 8; ++i) compare(message, dNames[i], actual.d[i], expected.d[i]);
    for (int i = 0; i < 7; ++i) compare(message, aNames[i], actual.a[i], expected.a[i]);
    compare(message, "usp", actual.usp, expected.usp);
    compare(message, "ssp", actual.ssp, expected.ssp);
    compare(message, "sr", actual.sr, expected.sr);
    compare(message, "pc", actual.pc & SparseBus::addressMask, expected.pc & SparseBus::addressMask);
    int ramErrors = 0;
    for (const auto &[address, value] : test.final.ram) {
        const uint8_t got = bus.read8(address);
        if (got != value && ramErrors++ < 4) {
            message.append("[").append(hex(address)).append("]=").append(hex(got));
            message.append(" (expected ").append(hex(value)).append(") ");
        }
    }
    if (ramErrors > 4) message.append("(").append(std::to_string(ramErrors)).append(" ram bytes differ) ");
    result.statePassed = message.empty();
    return result;
}

} // namespace matneo::singlestep
