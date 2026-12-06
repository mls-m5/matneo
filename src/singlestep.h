#pragma once

// Runner for SingleStepTests/680x0 (https://github.com/SingleStepTests/680x0):
// JSON test files with the 68000 state before and after one instruction. See
// docs/cpu.md. Used by the matneo-cputest tool; independent of the file system
// (the caller reads the .json.gz bytes).

#include "cpu.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace matneo::singlestep {

struct CpuState {
    CpuRegisters registers; // a[7] is the active stack pointer (ssp or usp by sr)
    std::array<uint16_t, 2> prefetch{};
    std::vector<std::pair<uint32_t, uint8_t>> ram;
};

struct Test {
    std::string name;
    CpuState initial;
    CpuState final;
    int length = 0; // clock cycles
};

// Strips the gzip header and inflates the deflate stream.
std::string gunzip(std::string_view data);

// Parses a test file (a JSON array of tests). Throws std::invalid_argument.
std::vector<Test> parseTests(std::string_view json);

struct Result {
    bool statePassed = false;  // registers, sr, pc and ram
    bool cyclesPassed = false; // step() returned `length`
    int cycles = 0;
    std::string message; // differences, empty when statePassed
};

// Runs one test on a fresh Cpu with a sparse 24-bit memory.
Result runTest(const Test &test);

} // namespace matneo::singlestep
