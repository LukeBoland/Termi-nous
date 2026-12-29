#include "EverythingIpc.h"
#include "GuardedProc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstddef>
#include <cstring>

namespace tn::everything {

namespace {

// Everything's IPC, as its SDK (everything_ipc.h) describes it.
constexpr wchar_t kEverythingClass[] = L"EVERYTHING_TASKBAR_NOTIFICATION";
constexpr ULONG_PTR kCopyDataQueryW = 2;
constexpr DWORD kItemFolder = 0x1;

struct QueryW {
    DWORD replyHwnd;
    DWORD replyCopyDataMessage;
    DWORD searchFlags;
    DWORD offset;
    DWORD maxResults;
    WCHAR searchString[1];  // as long as it needs to be, with its NUL
};

struct ItemW {
    DWORD flags;
    DWORD filenameOffset;  // from the start of the list
    DWORD pathOffset;
};

struct ListW {
    DWORD totalFolders, totalFiles, totalItems;
    DWORD numFolders, numFiles, numItems;
    DWORD offset;
    ItemW items[1];
};

constexpr ULONG_PTR kReplyId = 0x544E4556;  // 'TNEV': which reply is ours
constexpr wchar_t kReplyClass[] = L"TermiNousEverythingReply";

struct Waiting {
    std::vector<Hit>* out = nullptr;
    bool answered = false;
};

LRESULT CALLBACK ReplyProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_COPYDATA) {
        auto* waiting = reinterpret_cast<Waiting*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (!waiting || !cds || cds->dwData != kReplyId || !cds->lpData) return FALSE;
        if (!ParseEverythingReply(cds->lpData, cds->cbData, *waiting->out)) return FALSE;
        waiting->answered = true;
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

HINSTANCE ThisModule() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ReplyProc), &self);
    return self;
}

}  // namespace

bool ParseEverythingReply(const void* data, size_t size, std::vector<Hit>& out) {
    const size_t header = offsetof(ListW, items);
    if (!data || size < header) return false;
    const auto* base = static_cast<const unsigned char*>(data);
    DWORD numItems = 0;
    std::memcpy(&numItems, base + offsetof(ListW, numItems), sizeof(numItems));
    // Every offset is checked against the size of what came, so a bad reply can't make it read elsewhere. Copied
    // out rather than read in place: offsets needn't be aligned.
    auto text = [&](DWORD offset) -> std::wstring {
        if (offset >= size) return {};
        const size_t room = (size - offset) / sizeof(wchar_t);
        std::wstring s;
        for (size_t n = 0; n < room; ++n) {
            wchar_t c = 0;
            std::memcpy(&c, base + offset + n * sizeof(wchar_t), sizeof(c));
            if (!c) break;
            s.push_back(c);
        }
        return s;
    };
    for (size_t i = 0; i < numItems && header + (i + 1) * sizeof(ItemW) <= size; ++i) {
        ItemW item{};
        std::memcpy(&item, base + header + i * sizeof(ItemW), sizeof(item));
        out.push_back({text(item.filenameOffset), text(item.pathOffset), (item.flags & kItemFolder) != 0});
    }
    return true;
}

void ForgetReplyClass() { UnregisterClassW(kReplyClass, ThisModule()); }

bool EverythingRunning() { return FindWindowW(kEverythingClass, nullptr) != nullptr; }

bool EverythingSearch(const std::wstring& query, unsigned maxResults, std::vector<Hit>& out, std::wstring& error) {
    out.clear();
    HWND everything = FindWindowW(kEverythingClass, nullptr);
    if (!everything) {
        error = L"Everything isn't running.";
        return false;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc = GuardedWindowProc<ReplyProc>;
    wc.hInstance = ThisModule();
    wc.lpszClassName = kReplyClass;
    RegisterClassW(&wc);  // fails harmlessly once it is registered
    HWND reply = CreateWindowExW(0, kReplyClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!reply) {
        error = L"Couldn't make a window for Everything's answer.";
        return false;
    }
    // Everything may run with more rights than this program; let its answer through.
    ChangeWindowMessageFilterEx(reply, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    Waiting waiting{&out, false};
    SetWindowLongPtrW(reply, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&waiting));

    const size_t bytes = offsetof(QueryW, searchString) + (query.size() + 1) * sizeof(wchar_t);
    std::vector<unsigned char> buffer(bytes, 0);
    auto* q = reinterpret_cast<QueryW*>(buffer.data());
    q->replyHwnd = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(reply));  // window handles fit in 32 bits
    q->replyCopyDataMessage = static_cast<DWORD>(kReplyId);
    q->searchFlags = 0;
    q->offset = 0;
    q->maxResults = maxResults;
    std::memcpy(q->searchString, query.c_str(), (query.size() + 1) * sizeof(wchar_t));
    COPYDATASTRUCT cds{kCopyDataQueryW, static_cast<DWORD>(bytes), buffer.data()};
    DWORD_PTR result = 0;
    const bool sent = SendMessageTimeoutW(everything, WM_COPYDATA, reinterpret_cast<WPARAM>(reply),
                                          reinterpret_cast<LPARAM>(&cds), SMTO_ABORTIFHUNG, 3000, &result) != 0 &&
                      result != 0;
    // The answer comes as a message of its own, perhaps after the query has returned.
    const ULONGLONG until = GetTickCount64() + 3000;
    while (sent && !waiting.answered && GetTickCount64() < until) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_SENDMESSAGE | QS_POSTMESSAGE);
        MSG msg;
        while (PeekMessageW(&msg, reply, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    }
    SetWindowLongPtrW(reply, GWLP_USERDATA, 0);
    DestroyWindow(reply);
    if (!sent) {
        error = L"Everything didn't take the search.";
        return false;
    }
    if (!waiting.answered) {
        error = L"Everything didn't answer.";
        return false;
    }
    return true;
}

}  // namespace tn::everything
