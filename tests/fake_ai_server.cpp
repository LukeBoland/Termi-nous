// A stand-in for an AI server such as llama-server, for testing that Termi-nous stops them cleanly before it exits. It
// runs until Ctrl+C, then takes its first argument in milliseconds to stop ("never": it doesn't), and adds what
// happened to the file TN_FAKE_SERVER_LOG names: "started", "Ctrl+C" and "stopped cleanly".
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

HANDLE g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);

void Say(const char* line) {
    std::printf("fake-server: %s\n", line);
    std::fflush(stdout);
    char* log = nullptr;
    size_t size = 0;
    if (_dupenv_s(&log, &size, "TN_FAKE_SERVER_LOG") != 0 || !log) return;
    std::FILE* f = nullptr;
    if (fopen_s(&f, log, "ab") == 0 && f) {
        std::fprintf(f, "%s\n", line);
        std::fclose(f);
    }
    std::free(log);
}

BOOL WINAPI OnControl(DWORD type) {
    if (type != CTRL_C_EVENT) return FALSE;  // as llama-server: its console closing just ends it
    SetEvent(g_stop);
    return TRUE;
}

}  // namespace

int main(int argc, char** argv) {
    const char* takes = argc > 1 ? argv[1] : "0";
    SetConsoleCtrlHandler(OnControl, TRUE);
    Say("started");
    WaitForSingleObject(g_stop, INFINITE);
    Say("Ctrl+C");
    Sleep(std::strcmp(takes, "never") == 0 ? INFINITE : static_cast<DWORD>(std::atoi(takes)));
    Say("stopped cleanly");
    return 0;
}
