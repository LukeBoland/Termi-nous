// Searching through Everything (voidtools), which must be running: its IPC query by WM_COPYDATA, answered the same way.
#pragma once

#include <string>
#include <vector>

namespace tn::everything {

struct Hit {
    std::wstring name, folder;
    bool isFolder = false;
    std::wstring full() const { return folder.empty() ? name : folder + (folder.back() == L'\\' ? L"" : L"\\") + name; }
};

// Whether Everything is running and can be asked.
bool EverythingRunning();

// Asks Everything for up to `maxResults` matches of `query`, in its own search syntax. Call it on a thread with a
// message loop: the answer comes as a message. False with a reason if it couldn't be asked or didn't answer.
bool EverythingSearch(const std::wstring& query, unsigned maxResults, std::vector<Hit>& out, std::wstring& error);

}  // namespace tn::everything
