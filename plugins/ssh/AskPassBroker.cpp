#include "AskPassBroker.h"

#include <atomic>
#include <map>
#include <mutex>

#include "../PluginKit.h"
#include "SecretVault.h"
#include "Utf.h"
#include "GuardedProc.h"

#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

namespace tn::askpass {

namespace {

constexpr const wchar_t* kClass = L"TermiNousAskPassBroker";

std::atomic<HWND> g_broker{nullptr};  // read from the SFTP connections' threads too
std::mutex g_lock;
std::map<std::string, std::string> g_grants;  // reference -> its token, for as long as the plugin is loaded
struct Secret {
    std::string token, value;
};
std::map<std::string, Secret> g_secrets;  // "once:..." -> the plugin's own secret, until revoked

// A token no other program can guess, or "" if Windows couldn't make one (then nothing is granted).
std::string NewToken() {
    unsigned char bytes[16] = {};
    if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) return {};
    static const char hex[] = "0123456789abcdef";
    std::string token;
    for (unsigned char b : bytes) {
        token.push_back(hex[b >> 4]);
        token.push_back(hex[b & 15]);
    }
    SecureZeroMemory(bytes, sizeof(bytes));
    return token;
}

// Whether `window` belongs to a process running this same program (the askpass box is Termi-nous run again).
bool IsOurProgram(HWND window) {
    DWORD pid = 0;
    if (!IsWindow(window) || !GetWindowThreadProcessId(window, &pid) || !pid) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const BOOL ok = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    CloseHandle(process);
    if (!ok || !plugin::Host()) return false;
    path.resize(size);
    return _wcsicmp(path.c_str(), plugin::Host()->ProgramPath(plugin::Host()->host)) == 0;
}

void Reply(HWND to, const std::string& answer) {
    COPYDATASTRUCT data{kAskPassReply, static_cast<DWORD>(answer.size()), const_cast<char*>(answer.data())};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(to, WM_COPYDATA, reinterpret_cast<WPARAM>(g_broker.load()), reinterpret_cast<LPARAM>(&data),
                        SMTO_ABORTIFHUNG, 5000, &result);
}

void Answer(HWND to, const std::string& request) {
    const size_t newline = request.find('\n');
    if (newline == std::string::npos) return;
    const std::string token = request.substr(0, newline), ref = request.substr(newline + 1);
    if (ref.rfind("once:", 0) == 0) {  // a secret of the plugin's own
        std::string answer;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            const auto it = g_secrets.find(ref);
            if (it == g_secrets.end() || token.empty() || it->second.token != token) return;
            answer = "1" + it->second.value;
        }
        if (IsOurProgram(to)) Reply(to, answer);
        WipeString(answer);
        return;
    }
    bool granted = false;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        const auto it = g_grants.find(ref);
        granted = it != g_grants.end() && !token.empty() && it->second == token;
    }
    if (!granted || !IsManagerRef(ref) || !IsOurProgram(to)) return;  // not answered at all
    std::string secret, why;
    if (!plugin::ReadSavedPassword(ref, "for ssh", nullptr, secret, why)) {
        Reply(to, "0" + why);
        return;
    }
    std::string answer = "1" + secret;
    WipeString(secret);
    Reply(to, answer);
    WipeString(answer);
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_COPYDATA) {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (!data || data->dwData != kAskPassRequest || !data->lpData || data->cbData == 0 || data->cbData > 8192)
            return FALSE;
        Answer(reinterpret_cast<HWND>(wParam), std::string(static_cast<const char*>(data->lpData), data->cbData));
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

bool OpenBroker() {
    if (g_broker) return true;
    WNDCLASSW wc{};
    wc.lpfnWndProc = GuardedWindowProc<Proc>;
    wc.hInstance = plugin::Module();
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);
    // A top-level window (hidden), not a message-only one, so that another process's SendMessage reaches it as any.
    g_broker = CreateWindowExW(0, kClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, plugin::Module(), nullptr);
    return g_broker != nullptr;
}

void CloseBroker() {
    if (g_broker) DestroyWindow(g_broker);
    g_broker = nullptr;
    UnregisterClassW(kClass, plugin::Module());
    std::lock_guard<std::mutex> lock(g_lock);
    g_grants.clear();
    for (auto& [ref, secret] : g_secrets) WipeString(secret.value);
    g_secrets.clear();
}

bool GrantSecret(const std::string& secret, std::string& ref, std::wstring& broker) {
    if (!g_broker) return false;
    const std::string id = NewToken(), token = NewToken();
    if (id.empty() || token.empty()) return false;
    ref = "once:" + id;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_secrets[ref] = {token, secret};
    }
    broker = std::to_wstring(reinterpret_cast<uintptr_t>(g_broker.load())) + L":" + Utf8ToWide(token);
    return true;
}

void Revoke(const std::string& ref) {
    std::lock_guard<std::mutex> lock(g_lock);
    const auto it = g_secrets.find(ref);
    if (it == g_secrets.end()) return;
    WipeString(it->second.value);
    g_secrets.erase(it);
}

std::wstring Grant(const std::string& ref) {
    if (!g_broker || !IsManagerRef(ref)) return {};
    std::lock_guard<std::mutex> lock(g_lock);
    std::string& token = g_grants[ref];
    if (token.empty()) token = NewToken();
    if (token.empty()) {  // no token to give: ssh asks for the password the usual way
        g_grants.erase(ref);
        return {};
    }
    return std::to_wstring(reinterpret_cast<uintptr_t>(g_broker.load())) + L":" + Utf8ToWide(token);
}

}  // namespace tn::askpass
