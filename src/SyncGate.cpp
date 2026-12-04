#include "SyncGate.h"

namespace tn {

namespace {

const std::string kBegin = "\x1b[?2026h";
const std::string kEnd = "\x1b[?2026l";

}  // namespace

std::string SyncGate::Pass(const std::string& data, uint64_t nowMs) {
    std::string out;
    std::string rest = held_ + data;
    held_.clear();
    for (;;) {
        if (!holding_) {
            // A start marker split between two reads isn't seen: that update is shown as it comes, as before.
            const size_t begin = rest.find(kBegin);
            if (begin == std::string::npos) {
                out += rest;
                return out;
            }
            out += rest.substr(0, begin + kBegin.size());
            rest.erase(0, begin + kBegin.size());
            holding_ = true;
            since_ = nowMs;
            continue;
        }
        const size_t end = rest.find(kEnd);
        if (end == std::string::npos) {
            held_ = std::move(rest);
            if (held_.size() > kMaxHoldBytes || nowMs - since_ > kMaxHoldMs) {
                out += held_;
                held_.clear();
                holding_ = false;
            }
            return out;
        }
        out += rest.substr(0, end + kEnd.size());
        rest.erase(0, end + kEnd.size());
        holding_ = false;
    }
}

std::string SyncGate::Expire(uint64_t nowMs) {
    if (!holding_ || nowMs - since_ <= kMaxHoldMs) return {};
    std::string out;
    out.swap(held_);
    holding_ = false;
    return out;
}

}  // namespace tn
