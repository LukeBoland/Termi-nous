// Robustness tests: every parser of outside input (tests/fuzz_targets.h) given edge cases and many seeded mutations
// of what it is meant to read, to show that no input runs past a buffer, uses memory after it is freed, follows a
// null pointer, or leaks.
//
//   - In a Debug build, the CRT's debug heap checks each target: a block written past its end or freed twice
//     (_CrtCheckMemory, after each target), and what is still allocated after a target has run that wasn't before
//     (a leak; each target runs once first, so that anything it keeps for good, such as a table built on first use,
//     isn't counted).
//   - Built with AddressSanitizer (the windows-x64-asan preset), any read or write out of bounds, on the heap or the
//     stack, and any use after free stops the program with a report.
//
// Edge cases for every target: no input at all (a null pointer with size 0), each single byte, each seed cut short
// at every length, each seed with each byte set to 0x00 and 0xFF in turn, and a megabyte of one byte, of a seed
// repeated, and of noise. Then TN_FUZZ_ITERATIONS mutations of the seeds (default 2000 for each target): bits
// flipped, bytes changed to edge values, ranges cut, repeated and spliced from other seeds, and long numbers put in.
//
//   robustness_tests [target...]                 all, or only those named
//   robustness_tests --input <target> <file>     one input, such as a robustness-failure.bin a failure left
//   robustness_tests --write-seeds <folder>      each target's samples in <folder>/<target>, to start libFuzzer from
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include "fuzz_targets.h"

namespace {

using tn::fuzz::Target;

int g_failures = 0;

void Fail(const std::string& what) {
    std::printf("FAIL   %s\n", what.c_str());
    ++g_failures;
}

// xorshift64*: the same mutations on every run.
struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t Next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 2685821657736338717ull;
    }
    size_t Below(size_t n) { return n ? static_cast<size_t>(Next() % n) : 0; }
};

const char* const kEdgeNumbers[] = {"0", "-1", "65535", "65536", "2147483647", "2147483648", "-2147483649",
                                    "4294967295", "4294967296", "9223372036854775807", "18446744073709551616",
                                    "99999999999999999999999999", "1e309", "-0", "NaN"};
const unsigned char kEdgeBytes[] = {0x00, 0x01, 0x07, 0x0A, 0x0D, 0x1B, 0x20, 0x22, 0x25, 0x3B, 0x5C, 0x7F,
                                    0x80, 0x9C, 0xC0, 0xE2, 0xF0, 0xFE, 0xFF};

std::string Mutate(const std::string& base, const std::vector<std::string>& seeds, Random& r) {
    std::string s = base;
    const int steps = 1 + static_cast<int>(r.Below(6));
    for (int i = 0; i < steps; ++i) {
        switch (r.Below(9)) {
            case 0:  // flip a bit
                if (!s.empty()) s[r.Below(s.size())] ^= static_cast<char>(1u << r.Below(8));
                break;
            case 1:  // an edge byte
                if (!s.empty()) s[r.Below(s.size())] = static_cast<char>(kEdgeBytes[r.Below(sizeof(kEdgeBytes))]);
                break;
            case 2: {  // insert random bytes
                std::string add(1 + r.Below(16), '\0');
                for (char& c : add) c = static_cast<char>(r.Next());
                s.insert(r.Below(s.size() + 1), add);
                break;
            }
            case 3:  // cut a range
                if (!s.empty()) {
                    const size_t at = r.Below(s.size());
                    s.erase(at, 1 + r.Below(s.size() - at));
                }
                break;
            case 4:  // repeat a range
                if (!s.empty() && s.size() < 65536) {
                    const size_t at = r.Below(s.size()), n = 1 + r.Below(std::min<size_t>(64, s.size() - at));
                    const std::string piece = s.substr(at, n);
                    const size_t times = 1 + r.Below(64);
                    std::string run;
                    for (size_t k = 0; k < times; ++k) run += piece;
                    s.insert(at, run);
                }
                break;
            case 5: {  // splice in part of another seed
                const std::string& other = seeds[r.Below(seeds.size())];
                if (!other.empty()) {
                    const size_t at = r.Below(other.size());
                    s.insert(r.Below(s.size() + 1), other.substr(at, 1 + r.Below(other.size() - at)));
                }
                break;
            }
            case 6:  // a long or extreme number
                s.insert(r.Below(s.size() + 1), kEdgeNumbers[r.Below(std::size(kEdgeNumbers))]);
                break;
            case 7:  // cut it short
                s.resize(r.Below(s.size() + 1));
                break;
            default:  // swap two bytes
                if (s.size() > 1) std::swap(s[r.Below(s.size())], s[r.Below(s.size())]);
                break;
        }
    }
    if (s.size() > (1u << 20)) s.resize(1u << 20);
    return s;
}

std::string Hex(const std::string& s) {
    std::string out;
    char b[4];
    for (size_t i = 0; i < s.size() && i < 96; ++i) {
        std::snprintf(b, sizeof(b), "%02x", static_cast<unsigned char>(s[i]));
        out += b;
    }
    return out + (s.size() > 96 ? "... (" + std::to_string(s.size()) + " bytes)" : "");
}

// The input being run, so that a failed assertion (an index out of range, in a Debug build) can say what it was, and
// keep the whole of it in robustness-failure.bin, beside the program, to run again.
const Target* g_target = nullptr;
const std::string* g_input = nullptr;

#ifdef _DEBUG
int ReportInput(int type, char* message, int* returnValue) {
    if (type == _CRT_WARN || !g_input) return FALSE;
    std::fprintf(stderr, "%s\nFAIL   %s: assertion failed for %s\n", message ? message : "", g_target ? g_target->name : "?",
                 Hex(*g_input).c_str());
    if (FILE* f = nullptr; fopen_s(&f, "robustness-failure.bin", "wb") == 0 && f) {
        std::fwrite(g_input->data(), 1, g_input->size(), f);
        std::fclose(f);
    }
    std::fflush(stderr);
    if (returnValue) *returnValue = 0;
    std::_Exit(3);
}
#endif

// An exception let out of a parser ends the thread it is on, and with it Termi-nous; each is a failure.
void Run(const Target& t, const std::string& input) {
    g_target = &t;
    g_input = &input;
    // In a block of exactly its size, so that AddressSanitizer sees a read past the end: a string has room after it.
    const std::unique_ptr<uint8_t[]> exact(new uint8_t[input.size()]);
    if (!input.empty()) std::memcpy(exact.get(), input.data(), input.size());
    try {
        t.run(exact.get(), input.size());
    } catch (const std::exception& e) {
        Fail(std::string(t.name) + ": an exception got out (" + e.what() + ") for " + Hex(input));
    } catch (...) {
        Fail(std::string(t.name) + ": an exception got out for " + Hex(input));
    }
}

// What one target is given: the edge cases, then the mutations.
size_t Exercise(const Target& t, int iterations) {
    size_t runs = 0;
    t.run(nullptr, 0);  // no input at all
    ++runs;
    for (int b = 0; b < 256; ++b, ++runs) Run(t, std::string(1, static_cast<char>(b)));
    for (const std::string& seed : t.seeds) {
        for (size_t n = 0; n <= seed.size(); ++n, ++runs) Run(t, seed.substr(0, n));
        if (seed.size() <= 600)
            for (size_t i = 0; i < seed.size(); ++i)
                for (char c : {'\0', '\xFF'}) {
                    std::string s = seed;
                    s[i] = c;
                    Run(t, s);
                    runs++;
                }
    }
    Random r(0xC0FFEE ^ std::hash<std::string>{}(t.name));
    std::string noise(1u << 20, '\0');
    for (char& c : noise) c = static_cast<char>(r.Next());
    std::string repeated;
    while (repeated.size() < (1u << 20)) repeated += t.seeds.empty() ? std::string("x") : t.seeds[0];
    for (const std::string& big : {std::string(1u << 20, 'A'), std::string(1u << 20, '\x1b'),
                                   std::string(1u << 20, '\0'), noise, repeated}) {
        Run(t, big);
        ++runs;
    }
    for (int i = 0; i < iterations; ++i, ++runs) {
        const std::string& base = t.seeds.empty() ? std::string() : t.seeds[r.Below(t.seeds.size())];
        Run(t, Mutate(base, t.seeds, r));
    }
    return runs;
}

bool Wanted(const char* name, int argc, char** argv) {
    if (argc < 2) return true;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], name) == 0) return true;
    return false;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("TN_ERROR_LOG", "NUL");  // not the user's error log
#endif
#ifdef _DEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    _CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, ReportInput);
#endif
    int iterations = 2000;
    char* env = nullptr;
    size_t envSize = 0;
    if (_dupenv_s(&env, &envSize, "TN_FUZZ_ITERATIONS") == 0 && env) iterations = std::max(0, std::atoi(env));
    std::free(env);
#if defined(__SANITIZE_ADDRESS__)
    std::printf("AddressSanitizer is on: out-of-bounds access and use after free stop the program.\n");
#elif defined(_DEBUG)
    std::printf("Debug heap: overruns and leaks are checked after each target.\n");
#endif
    if (argc == 3 && std::strcmp(argv[1], "--write-seeds") == 0) {  // --write-seeds <folder>: corpora for libFuzzer
        for (const Target& t : tn::fuzz::Targets()) {
            const std::filesystem::path folder = std::filesystem::path(argv[2]) / t.name;
            std::filesystem::create_directories(folder);
            for (size_t i = 0; i < t.seeds.size(); ++i) {
                std::ofstream out(folder / ("seed" + std::to_string(i)), std::ios::binary);
                out.write(t.seeds[i].data(), static_cast<std::streamsize>(t.seeds[i].size()));
            }
        }
        return 0;
    }
    if (argc == 4 && std::strcmp(argv[1], "--input") == 0) {  // --input <target> <file>: run one saved input
        std::ifstream in(argv[3], std::ios::binary);
        const std::string input((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const Target& t : tn::fuzz::Targets())
            if (std::strcmp(t.name, argv[2]) == 0) Run(t, input);
        std::printf("%d failed\n", g_failures);
        return g_failures ? 1 : 0;
    }
    for (const Target& t : tn::fuzz::Targets()) {
        if (!Wanted(t.name, argc, argv)) continue;
        const auto start = std::chrono::steady_clock::now();
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
        for (const std::string& seed : t.seeds) Run(t, seed);  // what it keeps for good is made now
        (void)tn::Json()[""];  // and the one empty value that every missing key gives
        _CrtMemState before{}, after{}, diff{};
        _CrtMemCheckpoint(&before);
#endif
        const size_t runs = Exercise(t, iterations);
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
        if (!_CrtCheckMemory()) Fail(std::string(t.name) + ": the heap was damaged (written past a block, or freed twice)");
        _CrtMemCheckpoint(&after);
        if (_CrtMemDifference(&diff, &before, &after) && (static_cast<intptr_t>(diff.lCounts[_NORMAL_BLOCK]) > 0 ||
                                                        static_cast<intptr_t>(diff.lCounts[_CLIENT_BLOCK]) > 0)) {
            Fail(std::string(t.name) + ": " + std::to_string(diff.lCounts[_NORMAL_BLOCK]) + " blocks (" +
                 std::to_string(diff.lSizes[_NORMAL_BLOCK]) + " bytes) still allocated afterwards: a leak");
            _CrtMemDumpAllObjectsSince(&before);
        }
#endif
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("ok     %-22s %8zu inputs  %6.1f s\n", t.name, runs, seconds);
        std::fflush(stdout);
    }
    std::error_code ec;
    std::filesystem::remove_all(tn::fuzz::ScratchFolder(), ec);
    std::printf("%d failed\n", g_failures);
    return g_failures ? 1 : 0;
}
