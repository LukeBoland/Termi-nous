// The More Settings page of the Settings window: every setting of settings.json that the other pages don't show, with
// what it is called there, how it is edited, and its text checked before it is saved (portable; used by tests).
#pragma once

#include <string>
#include <vector>

#include "Config.h"

namespace tn {

struct MoreSetting {
    enum class Kind { OnOff, Choice, Text, Number, WholeNumber, List, Object, Any };  // the last three as JSON
    std::string key, label, help;
    Kind kind = Kind::Any;
    Json usual;  // its default; null if there is none to go back to
    double least = 0, most = 0;
    std::vector<std::string> choices;
    Json value;  // as settings.json has it; null if it doesn't

    bool isJson() const { return kind == Kind::List || kind == Kind::Object || kind == Kind::Any; }
};

// All of them: the known ones, then what else `root` (settings.json) has, such as another plugin's.
std::vector<MoreSetting> MoreSettings(const Json& root, const Settings& settings);
// Whether another page of the Settings window has it, or Termi-nous writes it for itself.
bool IsOnAnotherPage(const std::string& key);

// What the box for changing it holds, its default if it isn't set.
std::string MoreSettingText(const MoreSetting& setting);
// The same in short, for the list. What is in a list or an object isn't shown, as it may be private.
std::string MoreSettingSummary(const MoreSetting& setting, const std::string& text);
// The text as what is saved. False, with why, if it can't be used.
bool ParseMoreSetting(const MoreSetting& setting, const std::string& text, Json& value, std::string& error);

}  // namespace tn
