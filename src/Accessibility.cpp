#include "Accessibility.h"

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <mutex>
#include <vector>

#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <oleauto.h>
#include <UIAutomation.h>
#pragma comment(lib, "uiautomationcore.lib")
#pragma comment(lib, "oleaut32.lib")
#endif

namespace tn {

namespace {

bool IsWordChar(wchar_t c) { return std::iswalnum(c) != 0 || c == L'_'; }

int LineStartOf(const std::wstring& text, int pos) {
    pos = std::clamp(pos, 0, static_cast<int>(text.size()));
    while (pos > 0 && text[static_cast<size_t>(pos - 1)] != L'\n') --pos;
    return pos;
}

int LineEndOf(const std::wstring& text, int pos) {
    pos = std::clamp(pos, 0, static_cast<int>(text.size()));
    while (pos < static_cast<int>(text.size()) && text[static_cast<size_t>(pos)] != L'\n') ++pos;
    if (pos < static_cast<int>(text.size()) && text[static_cast<size_t>(pos)] == L'\n') ++pos;
    return pos;
}

}  // namespace

std::string BuildAccessibleWindowName(const std::string& title, const std::string& section, const std::string& cwd,
                                      bool privacyMode, bool recording, bool elevated) {
    std::string out = "Termi-nous";
    const std::string primary = !title.empty() ? title : section;
    if (!primary.empty()) out += " - " + primary;
    if (!section.empty() && !title.empty() && section != title) out += ", " + section;
    if (!privacyMode && !cwd.empty()) out += " (" + cwd + ")";
    if (elevated) out += " [Admin]";
    if (recording) out += " [Recording]";
    if (privacyMode) out += " [Privacy]";
    return out;
}

std::string BuildOverlayAnnouncement(const std::string& modeName, const std::string& selectedLabel, int selectedIndex,
                                     int totalItems) {
    std::string out = modeName;
    if (!selectedLabel.empty()) {
        if (!out.empty()) out += ": ";
        out += selectedLabel;
    }
    if (totalItems > 0 && selectedIndex >= 0 && selectedIndex < totalItems) {
        out += ", " + std::to_string(selectedIndex + 1) + " of " + std::to_string(totalItems);
    }
    return out;
}

AccessibleSnapshot BuildTerminalSnapshot(const Terminal& term, size_t maxScrollbackLines) {
    AccessibleSnapshot snap;
    const int64_t top = term.screenTop();
    const int64_t end = term.endLine();
    const int64_t sbFirst = term.altScreen() ? top : std::max(term.firstLine(), top - static_cast<int64_t>(maxScrollbackLines));
    const int64_t curLine = top + std::clamp(term.cursorY(), 0, std::max(0, term.rows() - 1));
    const int curCol = std::clamp(term.cursorX(), 0, std::max(0, term.cols()));

    for (int64_t line = sbFirst; line < end; ++line) {
        if (line == top) snap.visibleStart = static_cast<int>(snap.text.size());
        const int rowStart = static_cast<int>(snap.text.size());
        const std::u32string u32 = term.LineText(line, true);
        const std::wstring w = U32ToWide(u32);
        if (line == curLine) {
            const size_t prefixLen = std::min<size_t>(static_cast<size_t>(curCol), u32.size());
            const int colOffset = static_cast<int>(U32ToWide(u32.substr(0, prefixLen)).size());
            snap.cursorOffset = rowStart + std::min(colOffset, static_cast<int>(w.size()));
        }
        snap.text += w;
        if (line + 1 < end) snap.text.push_back(L'\n');
    }
    snap.visibleEnd = static_cast<int>(snap.text.size());
    snap.selStart = snap.cursorOffset;
    snap.selEnd = snap.cursorOffset;
    return snap;
}

void ExpandAccessibleRange(const std::wstring& text, int& start, int& end, AccessibleTextUnit unit) {
    const int len = static_cast<int>(text.size());
    start = std::clamp(start, 0, len);
    end = std::clamp(end, start, len);
    switch (unit) {
        case AccessibleTextUnit::Document:
            start = 0;
            end = len;
            return;
        case AccessibleTextUnit::Line:
            start = LineStartOf(text, start);
            end = LineEndOf(text, end > start ? end - 1 : start);
            return;
        case AccessibleTextUnit::Character:
            if (start == end && end < len) ++end;
            return;
        case AccessibleTextUnit::Word: {
            if (len == 0) return;
            int s = std::min(start, len - 1);
            if (IsWordChar(text[static_cast<size_t>(s)])) {
                while (s > 0 && IsWordChar(text[static_cast<size_t>(s - 1)])) --s;
                int e = s;
                while (e < len && IsWordChar(text[static_cast<size_t>(e)])) ++e;
                start = s;
                end = e;
            } else {
                int e = s + 1;
                while (e < len && !IsWordChar(text[static_cast<size_t>(e)]) && text[static_cast<size_t>(e)] != L'\n') ++e;
                start = s;
                end = e;
            }
            return;
        }
    }
}

int MoveAccessibleOffset(const std::wstring& text, int offset, AccessibleTextUnit unit, int count) {
    const int len = static_cast<int>(text.size());
    offset = std::clamp(offset, 0, len);
    if (count == 0 || len == 0) return offset;
    switch (unit) {
        case AccessibleTextUnit::Document:
            return count > 0 ? len : 0;
        case AccessibleTextUnit::Character:
            return std::clamp(offset + count, 0, len);
        case AccessibleTextUnit::Line: {
            int pos = offset;
            if (count > 0) {
                for (int i = 0; i < count && pos < len; ++i) pos = LineEndOf(text, pos);
            } else {
                for (int i = 0; i < -count && pos > 0; ++i) {
                    const int ls = LineStartOf(text, pos);
                    if (ls < pos) pos = ls;
                    else pos = LineStartOf(text, ls - 1);
                }
            }
            return pos;
        }
        case AccessibleTextUnit::Word: {
            int pos = offset;
            if (count > 0) {
                for (int i = 0; i < count && pos < len; ++i) {
                    while (pos < len && IsWordChar(text[static_cast<size_t>(pos)])) ++pos;
                    while (pos < len && !IsWordChar(text[static_cast<size_t>(pos)])) ++pos;
                }
            } else {
                for (int i = 0; i < -count && pos > 0; ++i) {
                    while (pos > 0 && !IsWordChar(text[static_cast<size_t>(pos - 1)])) --pos;
                    while (pos > 0 && IsWordChar(text[static_cast<size_t>(pos - 1)])) --pos;
                }
            }
            return pos;
        }
    }
    return offset;
}

#ifdef _WIN32

namespace {

AccessibleTextUnit ToAccessibleUnit(TextUnit u) {
    switch (u) {
        case TextUnit_Character: return AccessibleTextUnit::Character;
        case TextUnit_Word: return AccessibleTextUnit::Word;
        case TextUnit_Line:
        case TextUnit_Paragraph: return AccessibleTextUnit::Line;
        case TextUnit_Page:
        case TextUnit_Document:
        default: return AccessibleTextUnit::Document;
    }
}

using RaiseNotificationFn = HRESULT(WINAPI*)(IRawElementProviderSimple*, NotificationKind, NotificationProcessing, BSTR, BSTR);

RaiseNotificationFn GetRaiseNotificationFn() {
    static RaiseNotificationFn fn = []() -> RaiseNotificationFn {
        HMODULE mod = GetModuleHandleW(L"uiautomationcore.dll");
        if (!mod) mod = LoadLibraryExW(L"uiautomationcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return mod ? reinterpret_cast<RaiseNotificationFn>(GetProcAddress(mod, "UiaRaiseNotificationEvent")) : nullptr;
    }();
    return fn;
}

class __declspec(uuid("5b1f0c52-6d0e-4c0b-9a57-3f1c1f6e2a94")) TerminalTextRange final : public ITextRangeProvider {
public:
    // The range as ours, or null. Asked through COM: dynamic_cast isn't safe on an object of somebody else's.
    static const TerminalTextRange* From(ITextRangeProvider* range) {
        void* ours = nullptr;
        if (!range || FAILED(range->QueryInterface(__uuidof(TerminalTextRange), &ours))) return nullptr;
        range->Release();  // the caller's own reference keeps it
        return static_cast<const TerminalTextRange*>(static_cast<ITextRangeProvider*>(ours));
    }

    TerminalTextRange(IRawElementProviderSimple* owner, std::wstring text, int start, int end)
        : owner_(owner), text_(std::move(text)), start_(std::clamp(start, 0, static_cast<int>(text_.size()))),
          end_(std::clamp(end, start_, static_cast<int>(text_.size()))) {
        if (owner_) owner_->AddRef();
    }
    ~TerminalTextRange() {
        if (owner_) owner_->Release();
    }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ITextRangeProvider) || riid == __uuidof(TerminalTextRange)) {
            *ppv = static_cast<ITextRangeProvider*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG n = static_cast<ULONG>(--refs_);
        if (n == 0) delete this;
        return n;
    }

    IFACEMETHODIMP Clone(ITextRangeProvider** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = new TerminalTextRange(owner_, text_, start_, end_);
        return S_OK;
    }
    IFACEMETHODIMP Compare(ITextRangeProvider* range, BOOL* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = FALSE;
        const auto* other = From(range);
        if (other && other->start_ == start_ && other->end_ == end_) *pRetVal = TRUE;
        return S_OK;
    }
    IFACEMETHODIMP CompareEndpoints(TextPatternRangeEndpoint ep, ITextRangeProvider* target,
                                    TextPatternRangeEndpoint targetEp, int* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        const auto* other = From(target);
        if (!other) return E_INVALIDARG;
        const int a = ep == TextPatternRangeEndpoint_Start ? start_ : end_;
        const int b = targetEp == TextPatternRangeEndpoint_Start ? other->start_ : other->end_;
        *pRetVal = a < b ? -1 : (a > b ? 1 : 0);
        return S_OK;
    }
    IFACEMETHODIMP ExpandToEnclosingUnit(TextUnit unit) override {
        ExpandAccessibleRange(text_, start_, end_, ToAccessibleUnit(unit));
        return S_OK;
    }
    IFACEMETHODIMP FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, ITextRangeProvider** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP FindText(BSTR text, BOOL backward, BOOL ignoreCase, ITextRangeProvider** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = nullptr;
        if (!text || !*text) return S_OK;
        std::wstring needle(text);
        std::wstring hay = text_.substr(static_cast<size_t>(start_), static_cast<size_t>(end_ - start_));
        if (ignoreCase) {
            for (wchar_t& c : needle) c = static_cast<wchar_t>(std::towlower(c));
            for (wchar_t& c : hay) c = static_cast<wchar_t>(std::towlower(c));
        }
        const size_t pos = backward ? hay.rfind(needle) : hay.find(needle);
        if (pos != std::wstring::npos) {
            const int s = start_ + static_cast<int>(pos);
            *pRetVal = new TerminalTextRange(owner_, text_, s, s + static_cast<int>(needle.size()));
        }
        return S_OK;
    }
    IFACEMETHODIMP GetAttributeValue(TEXTATTRIBUTEID, VARIANT* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        VariantInit(pRetVal);
        return UiaGetReservedNotSupportedValue(&pRetVal->punkVal) == S_OK ? (pRetVal->vt = VT_UNKNOWN, S_OK) : S_OK;
    }
    IFACEMETHODIMP GetBoundingRectangles(SAFEARRAY** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = SafeArrayCreateVector(VT_R8, 0, 0);
        return S_OK;
    }
    IFACEMETHODIMP GetEnclosingElement(IRawElementProviderSimple** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = owner_;
        if (owner_) owner_->AddRef();
        return S_OK;
    }
    IFACEMETHODIMP GetText(int maxLength, BSTR* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        int len = std::max(0, end_ - start_);
        if (maxLength >= 0 && maxLength < len) len = maxLength;
        *pRetVal = SysAllocStringLen(text_.data() + start_, static_cast<UINT>(len));
        return *pRetVal ? S_OK : E_OUTOFMEMORY;
    }
    IFACEMETHODIMP Move(TextUnit unit, int count, int* pRetVal) override {
        const AccessibleTextUnit u = ToAccessibleUnit(unit);
        const int next = MoveAccessibleOffset(text_, start_, u, count);
        const int moved = next == start_ ? 0 : (count > 0 ? 1 : -1);
        start_ = end_ = next;
        if (pRetVal) *pRetVal = moved;
        return S_OK;
    }
    IFACEMETHODIMP MoveEndpointByUnit(TextPatternRangeEndpoint ep, TextUnit unit, int count, int* pRetVal) override {
        const AccessibleTextUnit u = ToAccessibleUnit(unit);
        int& target = ep == TextPatternRangeEndpoint_Start ? start_ : end_;
        const int before = target;
        target = MoveAccessibleOffset(text_, target, u, count);
        if (start_ > end_) {
            if (ep == TextPatternRangeEndpoint_Start) end_ = start_;
            else start_ = end_;
        }
        if (pRetVal) *pRetVal = target == before ? 0 : (count > 0 ? 1 : -1);
        return S_OK;
    }
    IFACEMETHODIMP MoveEndpointByRange(TextPatternRangeEndpoint ep, ITextRangeProvider* targetRange,
                                       TextPatternRangeEndpoint targetEp) override {
        const auto* other = From(targetRange);
        if (!other) return E_INVALIDARG;
        const int val = targetEp == TextPatternRangeEndpoint_Start ? other->start_ : other->end_;
        if (ep == TextPatternRangeEndpoint_Start) {
            start_ = std::clamp(val, 0, static_cast<int>(text_.size()));
            if (start_ > end_) end_ = start_;
        } else {
            end_ = std::clamp(val, 0, static_cast<int>(text_.size()));
            if (end_ < start_) start_ = end_;
        }
        return S_OK;
    }
    IFACEMETHODIMP Select() override { return S_OK; }
    IFACEMETHODIMP AddToSelection() override { return S_OK; }
    IFACEMETHODIMP RemoveFromSelection() override { return S_OK; }
    IFACEMETHODIMP ScrollIntoView(BOOL) override { return S_OK; }
    IFACEMETHODIMP GetChildren(SAFEARRAY** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = SafeArrayCreateVector(VT_UNKNOWN, 0, 0);
        return S_OK;
    }

private:
    std::atomic<long> refs_{1};
    IRawElementProviderSimple* owner_ = nullptr;
    std::wstring text_;
    int start_ = 0;
    int end_ = 0;
};

}  // namespace

class TerminalUiaProvider final : public IRawElementProviderSimple, public ITextProvider {
public:
    TerminalUiaProvider(HWND hwnd, std::function<AccessibleSnapshot()> readSnapshot)
        : hwnd_(hwnd), readSnapshot_(std::move(readSnapshot)) {}

    void Detach() {
        {
            std::lock_guard<std::mutex> lock(lock_);
            detached_ = true;
            readSnapshot_ = nullptr;
            hwnd_ = nullptr;
        }
        UiaDisconnectProvider(static_cast<IRawElementProviderSimple*>(this));
    }

    AccessibleSnapshot Snapshot() {
        std::function<AccessibleSnapshot()> fn;
        {
            std::lock_guard<std::mutex> lock(lock_);
            if (detached_) return {};
            fn = readSnapshot_;
        }
        return fn ? fn() : AccessibleSnapshot{};
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) {
            *ppv = static_cast<IRawElementProviderSimple*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(ITextProvider)) {
            *ppv = static_cast<ITextProvider*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG n = static_cast<ULONG>(--refs_);
        if (n == 0) delete this;
        return n;
    }

    // IRawElementProviderSimple
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID patternId, IUnknown** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        if (patternId == UIA_TextPatternId) {
            *pRetVal = static_cast<ITextProvider*>(this);
            AddRef();
            return S_OK;
        }
        *pRetVal = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID propertyId, VARIANT* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        VariantInit(pRetVal);
        switch (propertyId) {
            case UIA_ControlTypePropertyId:
                pRetVal->vt = VT_I4;
                pRetVal->lVal = UIA_DocumentControlTypeId;
                return S_OK;
            case UIA_NamePropertyId: {
                const AccessibleSnapshot snap = Snapshot();
                const std::wstring& n = snap.name.empty() ? std::wstring(L"Termi-nous") : snap.name;
                pRetVal->vt = VT_BSTR;
                pRetVal->bstrVal = SysAllocStringLen(n.data(), static_cast<UINT>(n.size()));
                return S_OK;
            }
            case UIA_LocalizedControlTypePropertyId:
                pRetVal->vt = VT_BSTR;
                pRetVal->bstrVal = SysAllocString(L"terminal");
                return S_OK;
            case UIA_AutomationIdPropertyId:
                pRetVal->vt = VT_BSTR;
                pRetVal->bstrVal = SysAllocString(L"TermiNousTerminal");
                return S_OK;
            case UIA_ClassNamePropertyId:
                pRetVal->vt = VT_BSTR;
                pRetVal->bstrVal = SysAllocString(L"TermiNousMainWindow");
                return S_OK;
            case UIA_IsContentElementPropertyId:
            case UIA_IsControlElementPropertyId:
            case UIA_IsKeyboardFocusablePropertyId:
            case UIA_IsTextPatternAvailablePropertyId:
                pRetVal->vt = VT_BOOL;
                pRetVal->boolVal = VARIANT_TRUE;
                return S_OK;
            case UIA_HasKeyboardFocusPropertyId:
                pRetVal->vt = VT_BOOL;
                pRetVal->boolVal = (hwnd_ && GetFocus() == hwnd_) ? VARIANT_TRUE : VARIANT_FALSE;
                return S_OK;
            case UIA_LiveSettingPropertyId:
                pRetVal->vt = VT_I4;
                pRetVal->lVal = Polite;
                return S_OK;
            default:
                return S_OK;
        }
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** pRetVal) override {
        if (!hwnd_) return UIA_E_ELEMENTNOTAVAILABLE;
        return UiaHostProviderFromHwnd(hwnd_, pRetVal);
    }

    // ITextProvider
    IFACEMETHODIMP GetSelection(SAFEARRAY** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        const AccessibleSnapshot snap = Snapshot();
        SAFEARRAY* sa = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
        if (!sa) return E_OUTOFMEMORY;
        auto* range = new TerminalTextRange(this, snap.text, snap.selStart, snap.selEnd);
        LONG idx = 0;
        SafeArrayPutElement(sa, &idx, static_cast<IUnknown*>(range));
        range->Release();
        *pRetVal = sa;
        return S_OK;
    }
    IFACEMETHODIMP GetVisibleRanges(SAFEARRAY** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        const AccessibleSnapshot snap = Snapshot();
        SAFEARRAY* sa = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
        if (!sa) return E_OUTOFMEMORY;
        auto* range = new TerminalTextRange(this, snap.text, snap.visibleStart, snap.visibleEnd);
        LONG idx = 0;
        SafeArrayPutElement(sa, &idx, static_cast<IUnknown*>(range));
        range->Release();
        *pRetVal = sa;
        return S_OK;
    }
    IFACEMETHODIMP RangeFromChild(IRawElementProviderSimple*, ITextRangeProvider** pRetVal) override {
        return get_DocumentRange(pRetVal);
    }
    IFACEMETHODIMP RangeFromPoint(UiaPoint, ITextRangeProvider** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        const AccessibleSnapshot snap = Snapshot();
        *pRetVal = new TerminalTextRange(this, snap.text, snap.cursorOffset, snap.cursorOffset);
        return S_OK;
    }
    IFACEMETHODIMP get_DocumentRange(ITextRangeProvider** pRetVal) override {
        if (!pRetVal) return E_POINTER;
        const AccessibleSnapshot snap = Snapshot();
        *pRetVal = new TerminalTextRange(this, snap.text, 0, static_cast<int>(snap.text.size()));
        return S_OK;
    }
    IFACEMETHODIMP get_SupportedTextSelection(SupportedTextSelection* pRetVal) override {
        if (!pRetVal) return E_POINTER;
        *pRetVal = SupportedTextSelection_Single;
        return S_OK;
    }

private:
    std::atomic<long> refs_{1};
    HWND hwnd_ = nullptr;
    std::mutex lock_;
    bool detached_ = false;
    std::function<AccessibleSnapshot()> readSnapshot_;
};

TerminalAccessibility::~TerminalAccessibility() { Detach(); }

void TerminalAccessibility::Attach(HWND hwnd, std::function<AccessibleSnapshot()> readSnapshot) {
    Detach();
    if (!hwnd) return;
    hwnd_ = hwnd;
    provider_ = new TerminalUiaProvider(hwnd, std::move(readSnapshot));
}

void TerminalAccessibility::Detach() {
    TerminalUiaProvider* const provider = std::exchange(provider_, nullptr);  // first: disconnecting can run messages that come here again
    hwnd_ = nullptr;
    if (!provider) return;
    provider->Detach();
    provider->Release();
}

bool TerminalAccessibility::HandleGetObject(WPARAM wParam, LPARAM lParam, LRESULT& resultOut) {
    if (!provider_ || !hwnd_ || static_cast<long>(lParam) != UiaRootObjectId) return false;
    resultOut = UiaReturnRawElementProvider(hwnd_, wParam, lParam, static_cast<IRawElementProviderSimple*>(provider_));
    return true;
}

void TerminalAccessibility::NotifyTextChanged() {
    if (!provider_ || !UiaClientsAreListening()) return;
    const uint64_t now = GetTickCount64();
    if (now - lastTextNotifyMs_ < 150) return;  // throttle rapid terminal floods
    lastTextNotifyMs_ = now;
    UiaRaiseAutomationEvent(static_cast<IRawElementProviderSimple*>(provider_), UIA_Text_TextChangedEventId);
}

void TerminalAccessibility::NotifySelectionChanged() {
    if (!provider_ || !UiaClientsAreListening()) return;
    UiaRaiseAutomationEvent(static_cast<IRawElementProviderSimple*>(provider_), UIA_Text_TextSelectionChangedEventId);
}

void TerminalAccessibility::NotifyNameChanged() {
    if (!provider_ || !UiaClientsAreListening()) return;
    const AccessibleSnapshot snap = provider_->Snapshot();
    VARIANT oldVal{}, newVal{};
    VariantInit(&oldVal);
    VariantInit(&newVal);
    newVal.vt = VT_BSTR;
    newVal.bstrVal = SysAllocStringLen(snap.name.data(), static_cast<UINT>(snap.name.size()));
    UiaRaiseAutomationPropertyChangedEvent(static_cast<IRawElementProviderSimple*>(provider_), UIA_NamePropertyId, oldVal,
                                           newVal);
    VariantClear(&newVal);
}

void TerminalAccessibility::Announce(const std::string& message, bool important) {
    if (!provider_ || message.empty() || !UiaClientsAreListening()) return;
    const RaiseNotificationFn raise = GetRaiseNotificationFn();
    if (!raise) return;
    const std::wstring wide = Utf8ToWide(message);
    BSTR text = SysAllocStringLen(wide.data(), static_cast<UINT>(wide.size()));
    BSTR activity = SysAllocString(L"TermiNousAnnouncement");
    if (text && activity) {
        raise(static_cast<IRawElementProviderSimple*>(provider_), NotificationKind_ActionCompleted,
              important ? NotificationProcessing_ImportantMostRecent : NotificationProcessing_MostRecent, text, activity);
    }
    if (text) SysFreeString(text);
    if (activity) SysFreeString(activity);
}

#endif  // _WIN32

}  // namespace tn
