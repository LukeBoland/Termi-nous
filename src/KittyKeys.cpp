#include "KittyKeys.h"

namespace tn {

std::string KittyEncode(KittyKey key, char32_t codepoint, uint8_t mods, int flags) {
    const bool disambiguate = (flags & 1) != 0, allKeys = (flags & 8) != 0;
    if (!disambiguate && !allKeys) return {};
    const int m = 1 + (mods & (kKittyShift | kKittyAlt | kKittyCtrl));
    auto csi = [&](uint32_t code) {
        return "\x1b[" + std::to_string(code) + (m > 1 ? ";" + std::to_string(m) : std::string()) + "u";
    };
    switch (key) {
        case KittyKey::Escape: return csi(27);  // so that it can't be taken for the start of a sequence
        case KittyKey::Enter:
        case KittyKey::Tab:
        case KittyKey::Backspace: {
            // Plain ones stay as they were, unless every key is to be reported.
            if (!allKeys && m == 1) return {};
            return csi(key == KittyKey::Enter ? 13 : key == KittyKey::Tab ? 9 : 127);
        }
        case KittyKey::Text:
            if (codepoint == 0) return {};
            // Text typed on its own, or with Shift, stays text; with Ctrl or Alt it would be ambiguous.
            if (!allKeys && !(mods & (kKittyCtrl | kKittyAlt))) return {};
            return csi(static_cast<uint32_t>(codepoint));
    }
    return {};
}

}  // namespace tn
