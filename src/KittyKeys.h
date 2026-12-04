// Keys as the Kitty keyboard protocol encodes them (CSI code ; modifiers u), for programs that ask for it, such as AI
// agents that tell Shift+Enter from Enter. Only the flags that change what is sent for a key press are used:
// 1 (disambiguate escape codes) and 8 (report all keys as escape codes).
#pragma once

#include <cstdint>
#include <string>

namespace tn {

enum class KittyKey { Text, Enter, Tab, Backspace, Escape };

// Modifier bits, as the protocol numbers them (the parameter sent is one more than their sum).
constexpr uint8_t kKittyShift = 1, kKittyAlt = 2, kKittyCtrl = 4;

// What to send for a key, or "" to send what would be sent without the protocol. `codepoint` is the key's own
// character for Text keys, unshifted and in lower case, such as 'a' for Shift+A.
std::string KittyEncode(KittyKey key, char32_t codepoint, uint8_t mods, int flags);

}  // namespace tn
