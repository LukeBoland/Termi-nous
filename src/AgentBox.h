// The two windows AI agents have to do with: the one that shows a code to give to an agent, and the one that asks
// whether an agent may do something.
//
// An agent runs as the user, so it can look at the screen, read windows' texts and send them clicks. So:
//   - The code is painted, not a control's text, in a window that Windows leaves out of screenshots and recordings
//     (WDA_EXCLUDEFROMCAPTURE). If Windows won't, the code isn't shown at all.
//   - Saying yes takes the real mouse or keyboard: clicks and keys posted by a program, simulated ones (SendInput) and
//     UI Automation's Invoke are ignored (GetCurrentInputMessageSource). Saying no works in any way.
//   - So does copying the code: once on the clipboard, any program can read it, the agent too.
// That is as far as it goes: a program with the user's rights could still change this one's memory or files.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Win32Common.h"

namespace tn {

class AgentBox {
public:
    struct Contents {
        std::wstring title, text;
        std::wstring detail;                // shown in a box of its own that scrolls, such as what would be typed
        std::string code;                   // with one, the second button copies it, and the window stays
        std::vector<std::wstring> buttons;  // the first says no, and is chosen by Esc, closing it or time running out
        unsigned lifeMs = 60000;
    };
    // `chosen` gets the number of the button, once; the window is hidden by then, and goes with this object.
    AgentBox(HINSTANCE instance, HMONITOR monitor, Contents contents, std::function<void(int)> chosen);
    ~AgentBox();
    AgentBox(const AgentBox&) = delete;
    AgentBox& operator=(const AgentBox&) = delete;

    bool shown() const { return hwnd_ != nullptr; }
    const std::wstring& problem() const { return problem_; }  // why it isn't

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ChildProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    void Paint();
    void Choose(int button);
    void Answer(int button);
    void Press(HWND child);
    void MoveFocus(HWND from, bool back);
    void TestAnswer();

    Contents contents_;
    std::function<void(int)> chosen_;
    std::wstring problem_;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr, codeFont_ = nullptr;
    std::vector<HWND> stops_;  // what Tab goes through: the detail, if any, and the buttons
    size_t firstButton_ = 0;
    HWND pressed_ = nullptr;   // the button a real mouse button went down on
    RECT codeRect_{};
    ULONGLONG shownAt_ = 0;
};

}  // namespace tn
