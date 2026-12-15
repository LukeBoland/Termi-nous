// A stand-in for Ollama's command line, for testing the AI Agents tab's Ollama models where Ollama isn't installed. It
// prints what it was asked to run ("fake-ollama: run qwen2.5:0.5b"), then answers each line typed with
// "fake-ollama reply: <the line>" until "/bye" or the end of its input, as `ollama run` chats. Each of those lines is
// also added to the file TN_FAKE_OLLAMA_LOG names, if it is set.
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void Say(const std::string& line) {
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
    char* log = nullptr;
    size_t size = 0;
    if (_dupenv_s(&log, &size, "TN_FAKE_OLLAMA_LOG") != 0 || !log) return;
    std::FILE* f = nullptr;
    if (*log && fopen_s(&f, log, "ab") == 0 && f) {
        std::fprintf(f, "%s\n", line.c_str());
        std::fclose(f);
    }
    std::free(log);
}

}  // namespace

int main(int argc, char** argv) {
    std::string args;
    for (int i = 1; i < argc; ++i) args += std::string(i > 1 ? " " : "") + argv[i];
    Say("fake-ollama: " + args);
    std::string line;
    while (std::printf(">>> "), std::fflush(stdout), std::getline(std::cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line == "/bye") break;
        Say("fake-ollama reply: " + line);
    }
    return 0;
}
