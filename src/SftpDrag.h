// Dragging remote files and folders out of the files sidebar into Explorer, as "virtual files": Explorer is told the
// names, sizes and times at once, and asks for each file's contents only when it is dropped, when it is downloaded.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "Sftp.h"

#ifdef _WIN32
struct IDataObject;  // COM's, from objidl.h
#endif

namespace tn {

// One file or folder that a drag would copy.
struct RemoteDragItem {
    std::string remote;     // its full remote path
    std::wstring relative;  // where it goes, relative to where it is dropped, with "\" between folders
    bool folder = false;
    uint64_t size = 0;
    uint32_t mtime = 0;     // seconds since 1970, or 0 if unknown
};

// What dragging `entries` of the remote `folder` would copy, with everything inside folders. Links are skipped, as are
// paths too long for Windows. Fails if there are more than `limit` items.
bool CollectDragItems(SftpClient& client, const std::string& folder, const std::vector<SftpEntry>& entries,
                      std::vector<RemoteDragItem>& out, int& skipped, std::string& error, size_t limit = 10000);

#ifdef _WIN32

// Downloads one remote file to a local one, waiting until it is there.
using DragFetch = std::function<bool(const std::string& remote, const std::filesystem::path& local, std::string& error)>;

// The data object for a drag: a shell data object around the virtual files, so that Explorer can also store what it
// likes on it. Files are fetched into `temp`, which is deleted when the object goes. Returns an owned reference, or
// nullptr. Needs OLE on this thread.
::IDataObject* CreateRemoteDataObject(std::vector<RemoteDragItem> items, DragFetch fetch,
                                           const std::filesystem::path& temp);

#endif

}  // namespace tn
