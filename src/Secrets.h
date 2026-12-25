// Secrets in text: what looks like one replaced by [REDACTED], for text that leaves the program (a session saved
// to a file, or output sent to an AI assistant).
#pragma once

#include <string>

namespace tn {

// The text with what looks like a secret replaced by [REDACTED]: private key blocks, API keys and tokens with known
// forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens), Authorization headers,
// passwords in URLs, options such as --password, and the values of settings named like password, secret, token or
// key. `count` gets how many. Text that can't be searched is left out as a whole, not passed on.
std::string RedactSecrets(const std::string& text, int* count = nullptr);

}  // namespace tn
