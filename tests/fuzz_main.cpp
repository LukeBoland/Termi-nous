// libFuzzer entry for the targets in fuzz_targets.h, built with -DTERMINOUS_FUZZ=ON (MSVC's /fsanitize=fuzzer, with
// AddressSanitizer). TN_FUZZ_TARGET names the target; corpus folders and libFuzzer's own options as usual:
//
//   set TN_FUZZ_TARGET=terminal
//   fuzz_targets corpus\terminal -max_total_time=600
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fuzz_targets.h"

namespace {

const tn::fuzz::Target* Chosen() {
    static const tn::fuzz::Target* chosen = [] {
        _putenv_s("TN_ERROR_LOG", "NUL");  // not the user's error log
        const char* name = std::getenv("TN_FUZZ_TARGET");
        for (const auto& t : tn::fuzz::Targets())
            if (name && std::strcmp(name, t.name) == 0) return &t;
        std::fprintf(stderr, "Set TN_FUZZ_TARGET to one of:");
        for (const auto& t : tn::fuzz::Targets()) std::fprintf(stderr, " %s", t.name);
        std::fprintf(stderr, "\n");
        std::exit(2);
        return static_cast<const tn::fuzz::Target*>(nullptr);
    }();
    return chosen;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    Chosen()->run(data, size);
    return 0;
}
