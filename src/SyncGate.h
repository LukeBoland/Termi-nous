// Synchronized output (DEC mode 2026): a program brackets an update with ESC [ ? 2026 h and ESC [ ? 2026 l so that it
// is shown whole. The gate holds back what comes between them, so that it reaches the terminal, and so the screen, at
// once. A program that never ends its update isn't waited for long.
#pragma once

#include <cstdint>
#include <string>

namespace tn {

class SyncGate {
public:
    static constexpr uint64_t kMaxHoldMs = 1000;
    static constexpr size_t kMaxHoldBytes = 8 << 20;

    // Takes what arrived at `nowMs`, and returns what should be shown now.
    std::string Pass(const std::string& data, uint64_t nowMs);
    // What has been held too long, if anything, to show now.
    std::string Expire(uint64_t nowMs);
    bool holding() const { return holding_; }

private:
    std::string held_;
    bool holding_ = false;
    uint64_t since_ = 0;
};

}  // namespace tn
