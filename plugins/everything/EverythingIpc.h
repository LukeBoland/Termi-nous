// Searching through Everything (voidtools), which must be running: its IPC query by WM_COPYDATA, answered the same way.
#pragma once

#include <string>
#include <vector>

#include "FileSearch.h"

namespace tn::everything {

using filesearch::Hit;

// Whether Everything is running and can be asked.
// The window class that gets the answers: its code goes with the plugin.
void ForgetReplyClass();
bool EverythingRunning();

// Asks Everything for up to `maxResults` matches of `query`, in its own search syntax. Call it on a thread with a
// message loop: the answer comes as a message. False with a reason if it couldn't be asked or didn't answer.
bool EverythingSearch(const std::wstring& query, unsigned maxResults, std::vector<Hit>& out, std::wstring& error);

// The matches in a reply to that query (EVERYTHING_IPC_LISTW), as any program could send one: every count and offset
// is checked against `size`. False if it is too short to be one.
bool ParseEverythingReply(const void* data, size_t size, std::vector<Hit>& out);

}  // namespace tn::everything
