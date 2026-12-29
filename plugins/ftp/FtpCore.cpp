#include "FtpCore.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "SecretVault.h"
#include "Timezone.h"

namespace tn::ftp {

namespace {

std::string Upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
    return s;
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return s;
}

bool AllDigits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// The code of a reply line ("230 ..." or "230-..."), or 0. `more` is set for "230-".
int LineCode(const std::string& line, bool& more) {
    if (line.size() < 3 || !std::isdigit(static_cast<unsigned char>(line[0])) ||
        !std::isdigit(static_cast<unsigned char>(line[1])) || !std::isdigit(static_cast<unsigned char>(line[2])))
        return 0;
    if (line.size() > 3 && line[3] != ' ' && line[3] != '-') return 0;
    more = line.size() > 3 && line[3] == '-';
    return (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
}

std::string AfterCode(const std::string& line) { return line.size() > 4 ? line.substr(4) : std::string(); }

// Days since 1970-01-01 of a date in the proleptic Gregorian calendar.
int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

int64_t Seconds(int y, int mo, int d, int h, int mi, int s) {
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60) return -1;
    return DaysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 + mi * 60 + s;
}

int MonthOf(const std::string& name) {
    static const char* const kMonths[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    const std::string n = Lower(name);
    for (int i = 0; i < 12; ++i)
        if (n == kMonths[i]) return i + 1;
    return 0;
}

// The numbers in `s` in order, whatever separates them ("01-02-24" gives 1, 2, 24), and what follows the last.
std::vector<int> Numbers(const std::string& s, std::string* after = nullptr) {
    std::vector<int> out;
    size_t i = 0;
    while (i < s.size()) {
        if (std::isdigit(static_cast<unsigned char>(s[i]))) {
            int v = 0;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && v < 100000) v = v * 10 + (s[i++] - '0');
            out.push_back(v);
            if (after) after->clear();
        } else {
            if (after) after->push_back(s[i]);
            ++i;
        }
    }
    return out;
}

std::vector<std::string> Words(const std::string& line, size_t count, size_t& restAt) {
    // The first `count` words, separated by spaces; `restAt` is where what follows them starts (one space skipped).
    std::vector<std::string> words;
    size_t i = 0;
    while (words.size() < count) {
        while (i < line.size() && line[i] == ' ') ++i;
        if (i >= line.size()) break;
        const size_t start = i;
        while (i < line.size() && line[i] != ' ') ++i;
        words.push_back(line.substr(start, i - start));
    }
    while (i < line.size() && line[i] == ' ') ++i;
    restAt = i;
    return words;
}

}  // namespace

bool ReplyReader::Feed(const std::string& line, Reply& out) {
    bool more = false;
    const int code = LineCode(line, more);
    if (code_ == 0) {
        if (code == 0) return false;  // not a reply: ignored
        if (more) {
            code_ = code;
            text_ = AfterCode(line);
            return false;
        }
        out = {code, AfterCode(line)};
        return true;
    }
    // Inside a multi-line reply: it ends with the same code and a space.
    if (code == code_ && !more) {
        const std::string last = AfterCode(line);
        out = {code_, last.empty() ? text_ : text_ + "\n" + last};
        code_ = 0;
        text_.clear();
        return true;
    }
    text_ += "\n" + line;
    return false;
}

bool ParsePasv(const std::string& text, std::string& host, int& port) {
    const size_t open = text.find('(');
    size_t start = open == std::string::npos ? std::string::npos : open + 1;
    if (start == std::string::npos) {
        // Some servers leave out the brackets: the first run of digits and commas.
        start = text.find_first_of("0123456789");
        if (start == std::string::npos) return false;
    }
    int n[6];
    size_t i = start;
    for (int k = 0; k < 6; ++k) {
        if (i >= text.size() || !std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        int v = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            v = v * 10 + (text[i] - '0');
            if (v > 255) return false;
            ++i;
        }
        n[k] = v;
        if (k < 5) {
            if (i >= text.size() || text[i] != ',') return false;
            ++i;
        }
    }
    host = std::to_string(n[0]) + "." + std::to_string(n[1]) + "." + std::to_string(n[2]) + "." + std::to_string(n[3]);
    port = n[4] * 256 + n[5];
    return port > 0;
}

bool ParseEpsv(const std::string& text, int& port) {
    const size_t open = text.find('(');
    if (open == std::string::npos || open + 4 >= text.size()) return false;
    const char d = text[open + 1];  // the delimiter, usually "|"
    if (text[open + 2] != d || text[open + 3] != d) return false;
    size_t i = open + 4;
    int v = 0;
    const size_t digits = i;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
        v = v * 10 + (text[i] - '0');
        if (v > 65535) return false;
        ++i;
    }
    if (i == digits || i >= text.size() || text[i] != d) return false;
    port = v;
    return port > 0;
}

std::string ParsePwd(const std::string& text) {
    const size_t open = text.find('"');
    if (open == std::string::npos) return {};
    std::string out;
    for (size_t i = open + 1; i < text.size(); ++i) {
        if (text[i] == '"') {
            if (i + 1 < text.size() && text[i + 1] == '"') {
                out.push_back('"');
                ++i;
            } else {
                return out;
            }
        } else {
            out.push_back(text[i]);
        }
    }
    return {};  // no closing quote
}

std::vector<std::string> ParseFeatures(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {  // "Features:" or the like
            first = false;
            continue;
        }
        if (line.empty() || line[0] != ' ') continue;
        size_t at = 0;
        const auto words = Words(line, 1, at);
        if (!words.empty()) out.push_back(Upper(words[0]));
    }
    return out;
}

int64_t ParseMlsdTime(const std::string& text) {
    const std::string digits = text.substr(0, text.find('.'));
    if (digits.size() != 14 || !AllDigits(digits)) return -1;
    auto num = [&](size_t at, size_t n) { return std::stoi(digits.substr(at, n)); };
    return Seconds(num(0, 4), num(4, 2), num(6, 2), num(8, 2), num(10, 2), num(12, 2));
}

bool ParseMlsdLine(const std::string& line, Entry& out) {
    // Facts, each "name=value;", then a space and the name.
    const size_t space = line.find(' ');
    if (space == std::string::npos || space + 1 >= line.size()) return false;
    out = Entry{};
    out.name = line.substr(space + 1);
    std::string type;
    std::istringstream facts(line.substr(0, space));
    std::string fact;
    while (std::getline(facts, fact, ';')) {
        const size_t eq = fact.find('=');
        if (eq == std::string::npos) continue;
        const std::string name = Lower(fact.substr(0, eq));
        const std::string value = fact.substr(eq + 1);
        if (name == "type") {
            type = Lower(value);
        } else if (name == "size" && AllDigits(value) && value.size() < 20) {
            out.size = std::stoull(value);
            out.hasSize = true;
        } else if (name == "modify") {
            out.modified = ParseMlsdTime(value);
            out.modifiedUtc = out.modified >= 0;
        }
    }
    if (type == "cdir" || type == "pdir" || out.name == "." || out.name == "..") return false;
    // "OS.unix=slink:/target" and the like are links; plain "dir" is a folder.
    out.folder = type == "dir";
    out.link = type.rfind("os.unix=slink", 0) == 0 || type.rfind("os.unix=symlink", 0) == 0;
    return true;
}

bool ParseListLine(const std::string& line, int64_t now, Entry& out) {
    out = Entry{};
    if (line.empty()) return false;
    size_t rest = 0;
    // Windows (IIS): "01-02-24  03:04AM       <DIR>          docs" or "... 1234 file.txt".
    if (std::isdigit(static_cast<unsigned char>(line[0]))) {
        const auto w = Words(line, 3, rest);
        if (w.size() < 3 || rest >= line.size()) return false;
        const std::vector<int> date = Numbers(w[0]);
        std::string ap;
        const std::vector<int> time = Numbers(w[1], &ap);
        if (date.size() != 3 || time.size() != 2) return false;
        int mo = date[0], d = date[1], y = date[2], h = time[0], mi = time[1];
        if (y < 100) y += y < 70 ? 2000 : 1900;
        ap = Upper(ap);
        if (ap == "PM" && h < 12) h += 12;
        if (ap == "AM" && h == 12) h = 0;
        out.modified = Seconds(y, mo, d, h, mi, 0);
        if (Upper(w[2]) == "<DIR>") {
            out.folder = true;
        } else if (AllDigits(w[2]) && w[2].size() < 20) {
            out.size = std::stoull(w[2]);
            out.hasSize = true;
        } else {
            return false;
        }
        out.name = line.substr(rest);
        return out.name != "." && out.name != "..";
    }
    // Unix: "drwxr-xr-x  2 me  me  4096 Jan  2 03:04 docs", the group sometimes left out, and a link's name followed by
    // " -> target".
    const char kind = line[0];
    if (std::string("-dlbcps").find(kind) == std::string::npos || line.size() < 10) return false;
    // Without a group, the size is the fourth word and the month the fifth: find the month, then the name is what
    // follows the day and the time (or year) after it.
    auto w = Words(line, 8, rest);
    size_t monthAt = 0;
    for (size_t i = 3; i < 6 && i < w.size(); ++i)
        if (MonthOf(w[i]) && AllDigits(w[i - 1])) {
            monthAt = i;
            break;
        }
    if (!monthAt) return false;
    w = Words(line, monthAt + 3, rest);
    if (w.size() < monthAt + 3) return false;
    if (rest >= line.size()) return false;
    const std::string& sizeWord = w[monthAt - 1];
    if (sizeWord.size() < 20) {
        out.size = std::stoull(sizeWord);
        out.hasSize = kind == '-';
    }
    const int mo = MonthOf(w[monthAt]);
    const int d = AllDigits(w[monthAt + 1]) && w[monthAt + 1].size() <= 2 ? std::stoi(w[monthAt + 1]) : 0;
    const std::string& when = w[monthAt + 2];
    int y = 0, h = 0, mi = 0;
    if (when.find(':') != std::string::npos) {
        const std::vector<int> time = Numbers(when);
        if (time.size() != 2) return false;
        h = time[0];
        mi = time[1];
        // A time instead of a year means within the last six months: this year's, or last year's if that would be
        // in the future.
        y = 1970 + static_cast<int>(now / 31556952);
        while (Seconds(y + 1, 1, 1, 0, 0, 0) <= now) ++y;
        while (y > 1970 && Seconds(y, 1, 1, 0, 0, 0) > now) --y;
        if (Seconds(y, mo, d, h, mi, 0) > now + 86400) --y;
    } else if (AllDigits(when) && when.size() <= 4) {
        y = std::stoi(when);
    }
    out.modified = Seconds(y, mo, d, h, mi, 0);
    std::string name = line.substr(rest);
    if (kind == 'l') {
        out.link = true;
        const size_t arrow = name.find(" -> ");
        if (arrow != std::string::npos) name = name.substr(0, arrow);
    }
    out.folder = kind == 'd';
    out.name = name;
    return !name.empty() && name != "." && name != "..";
}

std::vector<Entry> ParseListing(const std::string& text, bool mlsd, int64_t now) {
    std::vector<Entry> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Entry e;
        if (mlsd ? ParseMlsdLine(line, e) : ParseListLine(line, now, e)) {
            // A name is one of this folder's: with a slash, it could lead out of it (deleting the folder would follow it).
            if (e.name.find_first_of("/\\") == std::string::npos) out.push_back(std::move(e));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        if (a.folder != b.folder) return a.folder;
        return Lower(a.name) < Lower(b.name);
    });
    return out;
}

bool SafeArgument(const std::string& s) {
    return !s.empty() && s.find_first_of("\r\n") == std::string::npos && s.find('\0') == std::string::npos;
}

std::string Join(const std::string& folder, const std::string& name) {
    if (folder.empty()) return name;
    return folder.back() == '/' ? folder + name : folder + "/" + name;
}

std::string Parent(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    const size_t slash = p.rfind('/');
    if (slash == std::string::npos) return "/";
    return slash == 0 ? "/" : p.substr(0, slash);
}

const char* SecurityName(Security s) {
    switch (s) {
        case Security::kImplicitTls: return "implicit";
        case Security::kNone: return "none";
        default: return "tls";
    }
}

Security SecurityFromName(const std::string& name) {
    if (name == "implicit") return Security::kImplicitTls;
    if (name == "none") return Security::kNone;
    return Security::kExplicitTls;  // the safe default for anything else
}

Json SiteToJson(const Site& s) {
    Json j = Json::MakeObject();
    j.set("name", s.name);
    j.set("host", s.host);
    if (s.port != (s.security == Security::kImplicitTls ? 990 : 21)) j.set("port", s.port);
    if (!s.user.empty()) j.set("user", s.user);
    j.set("security", SecurityName(s.security));
    if (!s.folder.empty()) j.set("folder", s.folder);
    if (!s.certificate.empty()) j.set("certificate", s.certificate);
    if (!s.passwordFrom.empty()) j.set("passwordFrom", s.passwordFrom);
    if (s.production) j.set("production", true);
    if (!s.timezone.empty()) j.set("timezone", s.timezone);
    return j;
}

bool SiteFromJson(const Json& j, Site& out) {
    if (!j.isObject()) return false;
    Site s;
    s.host = j["host"].asString();
    if (s.host.empty() || s.host.find_first_of(" \t\r\n") != std::string::npos) return false;
    s.name = j["name"].asString(s.host);
    s.user = j["user"].asString();
    if (!s.user.empty() && !SafeArgument(s.user)) return false;
    s.security = SecurityFromName(j["security"].asString());
    s.port = j["port"].asInt(s.security == Security::kImplicitTls ? 990 : 21);
    if (s.port < 1 || s.port > 65535) return false;
    s.folder = j["folder"].asString();
    if (!s.folder.empty() && !SafeArgument(s.folder)) s.folder.clear();
    s.certificate = j["certificate"].asString();
    s.passwordFrom = j["passwordFrom"].asString();
    if (!ValidateCredentialRef(s.passwordFrom).empty()) s.passwordFrom.clear();
    s.production = j["production"].asBool(false);
    s.timezone = j["timezone"].asString();
    if (!ValidateTimezone(s.timezone)) s.timezone.clear();
    out = s;
    return true;
}

std::vector<Site> SitesFromJson(const Json& list) {
    std::vector<Site> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        Site s;
        if (SiteFromJson(list.at(i), s)) out.push_back(std::move(s));
    }
    return out;
}

Json SitesToJson(const std::vector<Site>& sites) {
    Json list = Json::MakeArray();
    for (const Site& s : sites) list.push(SiteToJson(s));
    return list;
}

std::string FormatFingerprint(const unsigned char* bytes, size_t size) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        if (i) out.push_back(':');
        out.push_back(kHex[bytes[i] >> 4]);
        out.push_back(kHex[bytes[i] & 15]);
    }
    return out;
}

}  // namespace tn::ftp
