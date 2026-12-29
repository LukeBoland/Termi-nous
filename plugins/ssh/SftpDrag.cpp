#include "SftpDrag.h"

#include <utility>

#ifdef _WIN32
#include "Utf.h"
#include "Win32Common.h"

#include <objidl.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <map>
#include <mutex>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#endif

namespace tn {

namespace {

std::wstring WideName(const std::string& remoteName) {
    // The same rules as for downloads, so that a drag and the Download command name things alike.
    const std::string name = WindowsFileName(remoteName);
#ifdef _WIN32
    return Utf8ToWide(name);
#else
    return std::wstring(name.begin(), name.end());
#endif
}

}  // namespace

bool CollectDragItems(SftpClient& client, const std::string& folder, const std::vector<SftpEntry>& entries,
                      std::vector<RemoteDragItem>& out, int& skipped, std::string& error, size_t limit) {
    out.clear();
    skipped = 0;
    // Each entry, then what is inside each folder, so that a folder comes before its contents.
    std::vector<std::pair<SftpEntry, std::pair<std::string, std::wstring>>> pending;  // entry, its folder, relative
    for (const SftpEntry& e : entries) pending.push_back({e, {folder, L""}});
    for (size_t i = 0; i < pending.size(); ++i) {
        const SftpEntry e = pending[i].first;
        const std::string parent = pending[i].second.first;
        const std::wstring relative =
            pending[i].second.second.empty() ? WideName(e.name) : pending[i].second.second + L"\\" + WideName(e.name);
        const uint32_t type = e.attrs.permissions & 0170000;
        const bool isFolder = e.attrs.isDirectory();
        if (!isFolder && (e.attrs.flags & SftpAttrs::kPermissions) && type != 0100000) {
            ++skipped;  // a link, a device...
            continue;
        }
        if (relative.size() >= 259) {  // what a drag can describe
            ++skipped;
            continue;
        }
        RemoteDragItem item;
        item.remote = SftpJoin(parent, e.name);
        item.relative = relative;
        item.folder = isFolder;
        item.size = isFolder ? 0 : e.attrs.size;
        item.mtime = (e.attrs.flags & SftpAttrs::kTimes) ? e.attrs.mtime : 0;
        out.push_back(item);
        if (out.size() > limit) {
            error = "That is more than " + std::to_string(limit) + " files and folders to drag. Use Download instead.";
            return false;
        }
        if (!isFolder) continue;
        std::vector<SftpEntry> inside;
        if (!client.List(item.remote, inside, error)) return false;
        for (const SftpEntry& child : inside) pending.push_back({child, {item.remote, relative}});
    }
    return true;
}

#ifdef _WIN32

namespace {

class RemoteDataObject : public IDataObject {
public:
    RemoteDataObject(std::vector<RemoteDragItem> items, DragFetch fetch, std::filesystem::path temp)
        : items_(std::move(items)), fetch_(std::move(fetch)), temp_(std::move(temp)) {
        descriptor_ = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
        contents_ = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
        preferred_ = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT));
    }
    virtual ~RemoteDataObject() {
        std::error_code ec;
        std::filesystem::remove_all(temp_, ec);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *out = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = InterlockedDecrement(&refs_);
        if (left == 0) delete this;
        return left;
    }

    // IDataObject
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
        if (!format || !medium) return E_INVALIDARG;
        const HRESULT can = QueryGetData(format);
        if (can != S_OK) return can;
        *medium = STGMEDIUM{};
        if (format->cfFormat == descriptor_) return Descriptors(medium);
        if (format->cfFormat == preferred_) {
            HGLOBAL g = GlobalAlloc(GHND, sizeof(DWORD));
            if (!g) return E_OUTOFMEMORY;
            auto* effect = static_cast<DWORD*>(GlobalLock(g));
            if (!effect) {
                GlobalFree(g);
                return E_OUTOFMEMORY;
            }
            *effect = DROPEFFECT_COPY;
            GlobalUnlock(g);
            medium->tymed = TYMED_HGLOBAL;
            medium->hGlobal = g;
            return S_OK;
        }
        return Contents(static_cast<size_t>(format->lindex), medium);
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
        if (!format) return E_INVALIDARG;
        if (format->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
        if (format->cfFormat == descriptor_ || format->cfFormat == preferred_)
            return (format->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
        if (format->cfFormat == contents_) {
            if (!(format->tymed & TYMED_ISTREAM)) return DV_E_TYMED;
            const LONG i = format->lindex;
            return i >= 0 && static_cast<size_t>(i) < items_.size() && !items_[static_cast<size_t>(i)].folder
                       ? S_OK
                       : DV_E_LINDEX;
        }
        return DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
        if (out) out->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
        if (direction != DATADIR_GET) return E_NOTIMPL;
        FORMATETC formats[] = {
            {descriptor_, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
            {contents_, nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM},
            {preferred_, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
        };
        return SHCreateStdEnumFmtEtc(static_cast<UINT>(std::size(formats)), formats, out);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    HRESULT Descriptors(STGMEDIUM* medium) {
        const size_t n = items_.size();
        const size_t bytes = sizeof(FILEGROUPDESCRIPTORW) + (n ? n - 1 : 0) * sizeof(FILEDESCRIPTORW);
        HGLOBAL g = GlobalAlloc(GHND, bytes);
        if (!g) return E_OUTOFMEMORY;
        auto* group = static_cast<FILEGROUPDESCRIPTORW*>(GlobalLock(g));
        if (!group) {
            GlobalFree(g);
            return E_OUTOFMEMORY;
        }
        group->cItems = static_cast<UINT>(n);
        for (size_t i = 0; i < n; ++i) {
            const RemoteDragItem& item = items_[i];
            FILEDESCRIPTORW& d = group->fgd[i];
            d.dwFlags = static_cast<DWORD>(FD_ATTRIBUTES | FD_PROGRESSUI | FD_UNICODE);
            d.dwFileAttributes = item.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            if (!item.folder) {
                d.dwFlags |= FD_FILESIZE;
                d.nFileSizeHigh = static_cast<DWORD>(item.size >> 32);
                d.nFileSizeLow = static_cast<DWORD>(item.size);
            }
            if (item.mtime) {
                // From seconds since 1970 to 100 ns steps since 1601.
                const uint64_t t = (static_cast<uint64_t>(item.mtime) + 11644473600ull) * 10000000ull;
                d.dwFlags |= FD_WRITESTIME;
                d.ftLastWriteTime.dwLowDateTime = static_cast<DWORD>(t);
                d.ftLastWriteTime.dwHighDateTime = static_cast<DWORD>(t >> 32);
            }
            wcsncpy_s(d.cFileName, item.relative.c_str(), _TRUNCATE);
        }
        GlobalUnlock(g);
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = g;
        return S_OK;
    }

    // Downloads the file now, the first time Explorer asks for it, and hands over a stream of the local copy.
    HRESULT Contents(size_t index, STGMEDIUM* medium) {
        std::lock_guard<std::mutex> hold(fetchLock_);  // Explorer may ask from several threads
        auto it = fetched_.find(index);
        if (it == fetched_.end()) {
            std::error_code ec;
            std::filesystem::create_directories(temp_, ec);
            const std::filesystem::path local = temp_ / std::to_wstring(index);
            std::string error;
            if (!fetch_ || !fetch_(items_[index].remote, local, error)) return E_FAIL;
            it = fetched_.emplace(index, local).first;
        }
        IStream* stream = nullptr;
        const HRESULT hr = SHCreateStreamOnFileEx(it->second.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, FILE_ATTRIBUTE_NORMAL,
                                                  FALSE, nullptr, &stream);
        if (FAILED(hr)) return hr;
        medium->tymed = TYMED_ISTREAM;
        medium->pstm = stream;
        return S_OK;
    }

    LONG refs_ = 1;
    std::vector<RemoteDragItem> items_;
    DragFetch fetch_;
    std::filesystem::path temp_;
    std::mutex fetchLock_;
    std::map<size_t, std::filesystem::path> fetched_;
    CLIPFORMAT descriptor_ = 0, contents_ = 0, preferred_ = 0;
};

}  // namespace

IDataObject* CreateRemoteDataObject(std::vector<RemoteDragItem> items, DragFetch fetch, const std::filesystem::path& temp) {
    auto* inner = new RemoteDataObject(std::move(items), std::move(fetch), temp);
    IDataObject* outer = nullptr;
    // The shell's data object keeps whatever Explorer sets on it (drag images, what the drop did), and asks ours for
    // the rest.
    const HRESULT hr = SHCreateDataObject(nullptr, 0, nullptr, inner, IID_PPV_ARGS(&outer));
    inner->Release();
    return SUCCEEDED(hr) ? outer : nullptr;
}

#endif  // _WIN32

}  // namespace tn
