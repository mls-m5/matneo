// matneo-cputest: runs SingleStepTests/680x0 (68000/v1/*.json.gz) on the CPU
// core and prints the pass rate per file. See docs/cpu.md.
//
//   matneo-cputest DIR [--only NAME] [--show N] [--expect FILE]
//
// --only NAME    run only NAME.json.gz (may be repeated)
// --show N       print the first N state failures and N cycle failures per file
// --expect FILE  FILE lists test files (one name per line, # comments) that must
//                pass 100 % on state; exit code 1 if one does not
// Exit code 77 (ctest: skipped) when DIR does not exist.

#include "singlestep.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace matneo;

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::set<std::string> readExpectations(const std::string &path) {
    std::set<std::string> names;
    std::istringstream lines(readFile(path));
    std::string line;
    while (std::getline(lines, line)) {
        if (const auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(0, 1);
        if (!line.empty()) names.insert(line);
    }
    return names;
}

int usage() {
    std::fprintf(stderr, "usage: matneo-cputest DIR [--only NAME]... [--show N] [--expect FILE]\n");
    return 2;
}

} // namespace

int main(int argc, char **argv) {
    std::string directory;
    std::set<std::string> only;
    std::string expectPath;
    int show = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--only" && i + 1 < argc) only.insert(argv[++i]);
        else if (arg == "--show" && i + 1 < argc) show = std::atoi(argv[++i]);
        else if (arg == "--expect" && i + 1 < argc) expectPath = argv[++i];
        else if (!arg.empty() && arg[0] != '-' && directory.empty()) directory = arg;
        else return usage();
    }
    if (directory.empty()) return usage();
    if (!std::filesystem::is_directory(directory)) {
        std::printf("%s: no such directory, skipped\n", directory.c_str());
        return 77;
    }

    try {
        const std::set<std::string> expected = expectPath.empty() ? std::set<std::string>{}
                                                                  : readExpectations(expectPath);
        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(directory)) {
            const std::string fileName = entry.path().filename().string();
            const std::string suffix = ".json.gz";
            if (fileName.size() <= suffix.size() || !fileName.ends_with(suffix)) continue;
            const std::string name = fileName.substr(0, fileName.size() - suffix.size());
            if (!only.empty() && !only.contains(name)) continue;
            files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());

        long totalTests = 0;
        long totalState = 0;
        long totalCycles = 0;
        int fullState = 0;
        int fullCycles = 0;
        std::vector<std::string> regressions;
        std::printf("%-14s %6s %8s %8s\n", "file", "tests", "state", "cycles");
        for (const auto &path : files) {
            const std::string fileName = path.filename().string();
            const std::string name = fileName.substr(0, fileName.size() - 8);
            const std::vector<singlestep::Test> tests = singlestep::parseTests(singlestep::gunzip(readFile(path)));
            long statePassed = 0;
            long cyclesPassed = 0;
            std::vector<std::string> stateFailures;
            std::vector<std::string> cycleFailures;
            for (const auto &test : tests) {
                const singlestep::Result result = singlestep::runTest(test);
                if (result.statePassed) ++statePassed;
                else if (static_cast<int>(stateFailures.size()) < show)
                    stateFailures.push_back(test.name + ": " + result.message);
                if (result.cyclesPassed) ++cyclesPassed;
                else if (static_cast<int>(cycleFailures.size()) < show)
                    cycleFailures.push_back(test.name + ": " + std::to_string(result.cycles) + " cycles (expected " +
                                            std::to_string(test.length) + ")");
            }
            const long count = static_cast<long>(tests.size());
            const auto percent = [count](long n) { return count ? 100.0 * static_cast<double>(n) / count : 100.0; };
            std::printf("%-14s %6ld %7.2f%% %7.2f%%\n", name.c_str(), count, percent(statePassed),
                        percent(cyclesPassed));
            for (const auto &line : stateFailures) std::printf("    state  %s\n", line.c_str());
            for (const auto &line : cycleFailures) std::printf("    cycles %s\n", line.c_str());
            totalTests += count;
            totalState += statePassed;
            totalCycles += cyclesPassed;
            if (statePassed == count) ++fullState;
            if (cyclesPassed == count) ++fullCycles;
            if (expected.contains(name) && statePassed != count) regressions.push_back(name);
        }
        const auto percent = [totalTests](long n) {
            return totalTests ? 100.0 * static_cast<double>(n) / static_cast<double>(totalTests) : 100.0;
        };
        std::printf("%-14s %6ld %7.2f%% %7.2f%%\n", "total", totalTests, percent(totalState), percent(totalCycles));
        std::printf("files 100%% on state: %d of %zu, on cycles: %d of %zu\n", fullState, files.size(), fullCycles,
                    files.size());
        if (!regressions.empty()) {
            std::printf("expected to pass but failed:");
            for (const auto &name : regressions) std::printf(" %s", name.c_str());
            std::printf("\n");
            return 1;
        }
    }
    catch (const std::exception &error) {
        std::fprintf(stderr, "matneo-cputest: %s\n", error.what());
        return 1;
    }
    return 0;
}
