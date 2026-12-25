#include "Timezone.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace tn {

namespace {

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct IanaEntry {
    const char* iana;
    const char* windowsName;
    int stdOffsetMinutes;  // fallback base offset on non-Windows builds
    bool listed;           // offered in the hosts' timezone lists (older names and aliases are read, not offered)
};

// IANA timezones mapped to Windows registry time zone keys (CLDR's windowsZones) for exact DST rules via Win32: every
// Windows time zone, with the main city of each and others often picked. Offsets are each key's standard one.
constexpr IanaEntry kIanaTable[] = {
    {"UTC", "UTC", 0, true},
    {"Etc/UTC", "UTC", 0, false},
    {"Etc/GMT", "UTC", 0, false},
    {"Pacific/Pago_Pago", "UTC-11", -660, true},
    {"America/Adak", "Aleutian Standard Time", -600, true},
    {"Pacific/Honolulu", "Hawaiian Standard Time", -600, true},
    {"Pacific/Marquesas", "Marquesas Standard Time", -570, true},
    {"America/Anchorage", "Alaskan Standard Time", -540, true},
    {"America/Tijuana", "Pacific Standard Time (Mexico)", -480, true},
    {"America/Los_Angeles", "Pacific Standard Time", -480, true},
    {"America/Vancouver", "Pacific Standard Time", -480, true},
    {"America/Phoenix", "US Mountain Standard Time", -420, true},
    {"America/Mazatlan", "Mountain Standard Time (Mexico)", -420, true},
    {"America/Denver", "Mountain Standard Time", -420, true},
    {"America/Edmonton", "Mountain Standard Time", -420, true},
    {"America/Boise", "Mountain Standard Time", -420, true},
    {"America/Whitehorse", "Yukon Standard Time", -420, true},
    {"America/Guatemala", "Central America Standard Time", -360, true},
    {"America/Costa_Rica", "Central America Standard Time", -360, true},
    {"America/El_Salvador", "Central America Standard Time", -360, true},
    {"America/Chicago", "Central Standard Time", -360, true},
    {"America/Winnipeg", "Central Standard Time", -360, true},
    {"Pacific/Easter", "Easter Island Standard Time", -360, true},
    {"America/Mexico_City", "Central Standard Time (Mexico)", -360, true},
    {"America/Monterrey", "Central Standard Time (Mexico)", -360, true},
    {"America/Regina", "Canada Central Standard Time", -360, true},
    {"America/Bogota", "SA Pacific Standard Time", -300, true},
    {"America/Lima", "SA Pacific Standard Time", -300, true},
    {"America/Panama", "SA Pacific Standard Time", -300, true},
    {"America/Cancun", "Eastern Standard Time (Mexico)", -300, true},
    {"America/New_York", "Eastern Standard Time", -300, true},
    {"America/Toronto", "Eastern Standard Time", -300, true},
    {"America/Detroit", "Eastern Standard Time", -300, true},
    {"America/Port-au-Prince", "Haiti Standard Time", -300, true},
    {"America/Havana", "Cuba Standard Time", -300, true},
    {"America/Indiana/Indianapolis", "US Eastern Standard Time", -300, true},
    {"America/Grand_Turk", "Turks And Caicos Standard Time", -300, true},
    {"America/Asuncion", "Paraguay Standard Time", -180, true},
    {"America/Halifax", "Atlantic Standard Time", -240, true},
    {"Atlantic/Bermuda", "Atlantic Standard Time", -240, true},
    {"America/Caracas", "Venezuela Standard Time", -240, true},
    {"America/Cuiaba", "Central Brazilian Standard Time", -240, true},
    {"America/La_Paz", "SA Western Standard Time", -240, true},
    {"America/Puerto_Rico", "SA Western Standard Time", -240, true},
    {"America/Santo_Domingo", "SA Western Standard Time", -240, true},
    {"America/Santiago", "Pacific SA Standard Time", -240, true},
    {"America/St_Johns", "Newfoundland Standard Time", -210, true},
    {"America/Araguaina", "Tocantins Standard Time", -180, true},
    {"America/Sao_Paulo", "E. South America Standard Time", -180, true},
    {"America/Cayenne", "SA Eastern Standard Time", -180, true},
    {"America/Argentina/Buenos_Aires", "Argentina Standard Time", -180, true},
    {"America/Buenos_Aires", "Argentina Standard Time", -180, false},
    {"America/Nuuk", "Greenland Standard Time", -120, true},
    {"America/Montevideo", "Montevideo Standard Time", -180, true},
    {"America/Punta_Arenas", "Magallanes Standard Time", -180, true},
    {"America/Miquelon", "Saint Pierre Standard Time", -180, true},
    {"America/Bahia", "Bahia Standard Time", -180, true},
    {"America/Noronha", "UTC-02", -120, true},
    {"Atlantic/Azores", "Azores Standard Time", -60, true},
    {"Atlantic/Cape_Verde", "Cape Verde Standard Time", -60, true},
    {"Europe/London", "GMT Standard Time", 0, true},
    {"Europe/Dublin", "GMT Standard Time", 0, true},
    {"Europe/Lisbon", "GMT Standard Time", 0, true},
    {"Atlantic/Canary", "GMT Standard Time", 0, true},
    {"Atlantic/Reykjavik", "Greenwich Standard Time", 0, true},
    {"Africa/Abidjan", "Greenwich Standard Time", 0, true},
    {"Africa/Accra", "Greenwich Standard Time", 0, true},
    {"Africa/Sao_Tome", "Sao Tome Standard Time", 0, true},
    {"Africa/Casablanca", "Morocco Standard Time", 0, true},
    {"Europe/Berlin", "W. Europe Standard Time", 60, true},
    {"Europe/Amsterdam", "W. Europe Standard Time", 60, true},
    {"Europe/Rome", "W. Europe Standard Time", 60, true},
    {"Europe/Stockholm", "W. Europe Standard Time", 60, true},
    {"Europe/Zurich", "W. Europe Standard Time", 60, true},
    {"Europe/Vienna", "W. Europe Standard Time", 60, true},
    {"Europe/Oslo", "W. Europe Standard Time", 60, true},
    {"Europe/Luxembourg", "W. Europe Standard Time", 60, true},
    {"Europe/Monaco", "W. Europe Standard Time", 60, true},
    {"Europe/Malta", "W. Europe Standard Time", 60, true},
    {"Europe/Budapest", "Central Europe Standard Time", 60, true},
    {"Europe/Prague", "Central Europe Standard Time", 60, true},
    {"Europe/Belgrade", "Central Europe Standard Time", 60, true},
    {"Europe/Bratislava", "Central Europe Standard Time", 60, true},
    {"Europe/Ljubljana", "Central Europe Standard Time", 60, true},
    {"Europe/Paris", "Romance Standard Time", 60, true},
    {"Europe/Brussels", "Romance Standard Time", 60, true},
    {"Europe/Madrid", "Romance Standard Time", 60, true},
    {"Europe/Copenhagen", "Romance Standard Time", 60, true},
    {"Europe/Warsaw", "Central European Standard Time", 60, true},
    {"Europe/Zagreb", "Central European Standard Time", 60, true},
    {"Europe/Sarajevo", "Central European Standard Time", 60, true},
    {"Europe/Skopje", "Central European Standard Time", 60, true},
    {"Africa/Lagos", "W. Central Africa Standard Time", 60, true},
    {"Africa/Algiers", "W. Central Africa Standard Time", 60, true},
    {"Africa/Tunis", "W. Central Africa Standard Time", 60, true},
    {"Asia/Amman", "Jordan Standard Time", 180, true},
    {"Europe/Bucharest", "GTB Standard Time", 120, true},
    {"Europe/Athens", "GTB Standard Time", 120, true},
    {"Asia/Nicosia", "GTB Standard Time", 120, true},
    {"Asia/Beirut", "Middle East Standard Time", 120, true},
    {"Africa/Cairo", "Egypt Standard Time", 120, true},
    {"Europe/Chisinau", "E. Europe Standard Time", 120, true},
    {"Asia/Damascus", "Syria Standard Time", 180, true},
    {"Asia/Hebron", "West Bank Standard Time", 120, true},
    {"Africa/Johannesburg", "South Africa Standard Time", 120, true},
    {"Africa/Harare", "South Africa Standard Time", 120, true},
    {"Africa/Maputo", "South Africa Standard Time", 120, true},
    {"Europe/Kyiv", "FLE Standard Time", 120, true},
    {"Europe/Kiev", "FLE Standard Time", 120, false},
    {"Europe/Helsinki", "FLE Standard Time", 120, true},
    {"Europe/Riga", "FLE Standard Time", 120, true},
    {"Europe/Sofia", "FLE Standard Time", 120, true},
    {"Europe/Tallinn", "FLE Standard Time", 120, true},
    {"Europe/Vilnius", "FLE Standard Time", 120, true},
    {"Asia/Jerusalem", "Israel Standard Time", 120, true},
    {"Africa/Juba", "South Sudan Standard Time", 120, true},
    {"Europe/Kaliningrad", "Kaliningrad Standard Time", 120, true},
    {"Africa/Khartoum", "Sudan Standard Time", 120, true},
    {"Africa/Tripoli", "Libya Standard Time", 120, true},
    {"Africa/Windhoek", "Namibia Standard Time", 120, true},
    {"Asia/Baghdad", "Arabic Standard Time", 180, true},
    {"Europe/Istanbul", "Turkey Standard Time", 180, true},
    {"Asia/Riyadh", "Arab Standard Time", 180, true},
    {"Asia/Kuwait", "Arab Standard Time", 180, true},
    {"Asia/Qatar", "Arab Standard Time", 180, true},
    {"Asia/Bahrain", "Arab Standard Time", 180, true},
    {"Europe/Minsk", "Belarus Standard Time", 180, true},
    {"Europe/Moscow", "Russian Standard Time", 180, true},
    {"Europe/Simferopol", "Russian Standard Time", 180, true},
    {"Africa/Nairobi", "E. Africa Standard Time", 180, true},
    {"Africa/Addis_Ababa", "E. Africa Standard Time", 180, true},
    {"Africa/Dar_es_Salaam", "E. Africa Standard Time", 180, true},
    {"Africa/Kampala", "E. Africa Standard Time", 180, true},
    {"Europe/Volgograd", "Volgograd Standard Time", 180, true},
    {"Asia/Tehran", "Iran Standard Time", 210, true},
    {"Asia/Dubai", "Arabian Standard Time", 240, true},
    {"Asia/Muscat", "Arabian Standard Time", 240, true},
    {"Europe/Astrakhan", "Astrakhan Standard Time", 240, true},
    {"Asia/Baku", "Azerbaijan Standard Time", 240, true},
    {"Europe/Samara", "Russia Time Zone 3", 240, true},
    {"Indian/Mauritius", "Mauritius Standard Time", 240, true},
    {"Indian/Reunion", "Mauritius Standard Time", 240, true},
    {"Europe/Saratov", "Saratov Standard Time", 240, true},
    {"Asia/Tbilisi", "Georgian Standard Time", 240, true},
    {"Asia/Yerevan", "Caucasus Standard Time", 240, true},
    {"Asia/Kabul", "Afghanistan Standard Time", 270, true},
    {"Asia/Tashkent", "West Asia Standard Time", 300, true},
    {"Asia/Qyzylorda", "Qyzylorda Standard Time", 300, true},
    {"Asia/Yekaterinburg", "Ekaterinburg Standard Time", 300, true},
    {"Asia/Karachi", "Pakistan Standard Time", 300, true},
    {"Asia/Kolkata", "India Standard Time", 330, true},
    {"Asia/Calcutta", "India Standard Time", 330, false},
    {"Asia/Colombo", "Sri Lanka Standard Time", 330, true},
    {"Asia/Kathmandu", "Nepal Standard Time", 345, true},
    {"Asia/Bishkek", "Central Asia Standard Time", 360, true},
    {"Asia/Almaty", "Central Asia Standard Time", 360, true},
    {"Asia/Dhaka", "Bangladesh Standard Time", 360, true},
    {"Asia/Thimphu", "Bangladesh Standard Time", 360, true},
    {"Asia/Omsk", "Omsk Standard Time", 360, true},
    {"Asia/Yangon", "Myanmar Standard Time", 390, true},
    {"Asia/Bangkok", "SE Asia Standard Time", 420, true},
    {"Asia/Jakarta", "SE Asia Standard Time", 420, true},
    {"Asia/Ho_Chi_Minh", "SE Asia Standard Time", 420, true},
    {"Asia/Phnom_Penh", "SE Asia Standard Time", 420, true},
    {"Asia/Barnaul", "Altai Standard Time", 420, true},
    {"Asia/Hovd", "W. Mongolia Standard Time", 420, true},
    {"Asia/Krasnoyarsk", "North Asia Standard Time", 420, true},
    {"Asia/Novosibirsk", "N. Central Asia Standard Time", 420, true},
    {"Asia/Tomsk", "Tomsk Standard Time", 420, true},
    {"Asia/Shanghai", "China Standard Time", 480, true},
    {"Asia/Hong_Kong", "China Standard Time", 480, true},
    {"Asia/Macau", "China Standard Time", 480, true},
    {"Asia/Irkutsk", "North Asia East Standard Time", 480, true},
    {"Asia/Singapore", "Singapore Standard Time", 480, true},
    {"Asia/Kuala_Lumpur", "Singapore Standard Time", 480, true},
    {"Asia/Manila", "Singapore Standard Time", 480, true},
    {"Asia/Makassar", "Singapore Standard Time", 480, true},
    {"Asia/Brunei", "Singapore Standard Time", 480, true},
    {"Australia/Perth", "W. Australia Standard Time", 480, true},
    {"Asia/Taipei", "Taipei Standard Time", 480, true},
    {"Asia/Ulaanbaatar", "Ulaanbaatar Standard Time", 480, true},
    {"Australia/Eucla", "Aus Central W. Standard Time", 525, true},
    {"Asia/Chita", "Transbaikal Standard Time", 540, true},
    {"Asia/Tokyo", "Tokyo Standard Time", 540, true},
    {"Asia/Jayapura", "Tokyo Standard Time", 540, true},
    {"Pacific/Palau", "Tokyo Standard Time", 540, true},
    {"Asia/Pyongyang", "North Korea Standard Time", 540, true},
    {"Asia/Seoul", "Korea Standard Time", 540, true},
    {"Asia/Yakutsk", "Yakutsk Standard Time", 540, true},
    {"Australia/Adelaide", "Cen. Australia Standard Time", 570, true},
    {"Australia/Broken_Hill", "Cen. Australia Standard Time", 570, true},
    {"Australia/Darwin", "AUS Central Standard Time", 570, true},
    {"Australia/Brisbane", "E. Australia Standard Time", 600, true},
    {"Australia/Lindeman", "E. Australia Standard Time", 600, true},
    {"Australia/Sydney", "AUS Eastern Standard Time", 600, true},
    {"Australia/Melbourne", "AUS Eastern Standard Time", 600, true},
    {"Australia/Canberra", "AUS Eastern Standard Time", 600, false},
    {"Pacific/Port_Moresby", "West Pacific Standard Time", 600, true},
    {"Pacific/Guam", "West Pacific Standard Time", 600, true},
    {"Australia/Hobart", "Tasmania Standard Time", 600, true},
    {"Asia/Vladivostok", "Vladivostok Standard Time", 600, true},
    {"Australia/Lord_Howe", "Lord Howe Standard Time", 630, true},
    {"Pacific/Bougainville", "Bougainville Standard Time", 660, true},
    {"Asia/Srednekolymsk", "Russia Time Zone 10", 660, true},
    {"Asia/Magadan", "Magadan Standard Time", 660, true},
    {"Pacific/Norfolk", "Norfolk Standard Time", 660, true},
    {"Asia/Sakhalin", "Sakhalin Standard Time", 660, true},
    {"Pacific/Guadalcanal", "Central Pacific Standard Time", 660, true},
    {"Pacific/Noumea", "Central Pacific Standard Time", 660, true},
    {"Asia/Kamchatka", "Russia Time Zone 11", 720, true},
    {"Pacific/Auckland", "New Zealand Standard Time", 720, true},
    {"Pacific/Tarawa", "UTC+12", 720, true},
    {"Pacific/Majuro", "UTC+12", 720, true},
    {"Pacific/Fiji", "Fiji Standard Time", 720, true},
    {"Pacific/Chatham", "Chatham Islands Standard Time", 765, true},
    {"Pacific/Fakaofo", "UTC+13", 780, true},
    {"Pacific/Tongatapu", "Tonga Standard Time", 780, true},
    {"Pacific/Apia", "Samoa Standard Time", 780, true},
    {"Pacific/Kiritimati", "Line Islands Standard Time", 840, true},
    // Names earlier versions offered that aren't IANA's own: still read from saved settings.
    {"Europe/Frankfurt", "W. Europe Standard Time", 60, false},
    {"Asia/Mumbai", "India Standard Time", 330, false},
};

const IanaEntry* FindIana(const std::string& tz) {
    const std::string l = Lower(tz);
    for (const IanaEntry& e : kIanaTable) {
        if (Lower(e.iana) == l) return &e;
    }
    return nullptr;
}

bool FormatCalendarParts(int year, int month, int day, int hour, int minute, bool includeDate, std::string& out) {
    char buf[32];
    if (includeDate) {
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", year, month, day, hour, minute);
    } else {
        snprintf(buf, sizeof(buf), "%02d:%02d", hour, minute);
    }
    out = buf;
    return true;
}

bool FormatOffsetTime(int64_t unixSeconds, int offsetMinutes, bool includeDate, std::string& out) {
    const int64_t shifted = unixSeconds + static_cast<int64_t>(offsetMinutes) * 60;
    const std::time_t tt = static_cast<std::time_t>(shifted);
    std::tm tmVal{};
#ifdef _WIN32
    if (gmtime_s(&tmVal, &tt) != 0) return false;
#else
    if (!gmtime_r(&tt, &tmVal)) return false;
#endif
    return FormatCalendarParts(tmVal.tm_year + 1900, tmVal.tm_mon + 1, tmVal.tm_mday, tmVal.tm_hour, tmVal.tm_min,
                               includeDate, out);
}

#ifdef _WIN32
struct RegTziFormat {
    LONG bias;
    LONG standardBias;
    LONG daylightBias;
    SYSTEMTIME standardDate;
    SYSTEMTIME daylightDate;
};

bool LoadWindowsDynamicTz(const std::string& winTzName, DYNAMIC_TIME_ZONE_INFORMATION& out) {
    if (winTzName.empty() || winTzName.size() > 128) return false;
    std::wstring keyPath = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\" + Utf8ToWide(winTzName);
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keyPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    RegTziFormat tzi{};
    DWORD sz = sizeof(tzi);
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(hKey, L"TZI", nullptr, &type, reinterpret_cast<BYTE*>(&tzi), &sz);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS || sz != sizeof(tzi)) return false;

    ZeroMemory(&out, sizeof(out));
    out.Bias = tzi.bias;
    out.StandardBias = tzi.standardBias;
    out.DaylightBias = tzi.daylightBias;
    out.StandardDate = tzi.standardDate;
    out.DaylightDate = tzi.daylightDate;
    const std::wstring wname = Utf8ToWide(winTzName);
    wcsncpy_s(out.TimeZoneKeyName, wname.c_str(), _TRUNCATE);
    out.DynamicDaylightTimeDisabled = FALSE;
    return true;
}

bool UnixToUtcSystemTime(int64_t unixSeconds, SYSTEMTIME& st) {
    if (unixSeconds < -11644473600LL) return false;
    ULARGE_INTEGER u{};
    u.QuadPart = (static_cast<uint64_t>(unixSeconds) + 11644473600ULL) * 10000000ULL;
    FILETIME ft{u.LowPart, u.HighPart};
    return FileTimeToSystemTime(&ft, &st) != FALSE;
}
#endif

bool IsPlausibleIanaName(const std::string& s) {
    const size_t slash = s.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= s.size()) return false;
    if (s.find("..") != std::string::npos || s.find("//") != std::string::npos) return false;
    if (s.back() == '/') return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '/' && c != '_' && c != '-' && c != '+') return false;
    }
    return std::isalpha(static_cast<unsigned char>(s[0])) != 0;
}

#ifdef _WIN32
// Whether Windows' own ICU has this IANA name. True without that ICU (Windows 10 before 1903), as nothing can tell.
bool WindowsKnowsIana(const std::string& name) {
    using Canonical = int32_t(__cdecl*)(const wchar_t*, int32_t, wchar_t*, int32_t, signed char*, int*);
    static const auto canonical = [] {
        const HMODULE icu = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return icu ? reinterpret_cast<Canonical>(GetProcAddress(icu, "ucal_getCanonicalTimeZoneID")) : nullptr;
    }();
    if (!canonical) return true;
    wchar_t buf[128];
    signed char known = 0;
    int error = 0;
    canonical(Utf8ToWide(name).c_str(), -1, buf, 128, &known, &error);
    return error <= 0 && known;
}
#endif

}  // namespace

bool IsRemoteKind(const std::string& kind) {
    const std::string k = Lower(Trim(kind));
    return k == "ssh" || k == "rdp" || k == "vnc" || k == "telnet" || k == "ftp" || k == "cloud" ||
           k == "vm" || k == "remote" || k == "rcon" || k == "web";
}

bool ParseFixedOffsetMinutes(const std::string& tz, int& offsetMinutesOut) {
    std::string s = Trim(tz);
    if (s.empty()) return false;
    std::string up = s;
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (up == "UTC" || up == "GMT" || up == "Z") {
        offsetMinutesOut = 0;
        return true;
    }
    if (up.rfind("UTC", 0) == 0 || up.rfind("GMT", 0) == 0) {
        up = up.substr(3);
    }
    if (up.empty() || (up[0] != '+' && up[0] != '-')) return false;
    const int sign = up[0] == '-' ? -1 : 1;
    const std::string rest = up.substr(1);
    if (rest.empty()) return false;

    int hours = 0, mins = 0;
    const size_t colon = rest.find(':');
    if (colon == std::string::npos) {
        if (rest.size() == 1 || rest.size() == 2) {
            for (unsigned char c : rest)
                if (!std::isdigit(c)) return false;
            hours = std::stoi(rest);
        } else if (rest.size() == 4) {
            for (unsigned char c : rest)
                if (!std::isdigit(c)) return false;
            hours = std::stoi(rest.substr(0, 2));
            mins = std::stoi(rest.substr(2, 2));
        } else {
            return false;
        }
    } else {
        const std::string hPart = rest.substr(0, colon);
        const std::string mPart = rest.substr(colon + 1);
        if (hPart.empty() || hPart.size() > 2 || mPart.size() != 2) return false;
        for (unsigned char c : hPart)
            if (!std::isdigit(c)) return false;
        for (unsigned char c : mPart)
            if (!std::isdigit(c)) return false;
        hours = std::stoi(hPart);
        mins = std::stoi(mPart);
    }
    if (hours > 14 || mins >= 60) return false;
    const int total = sign * (hours * 60 + mins);
    if (total < -720 || total > 840) return false;
    offsetMinutesOut = total;
    return true;
}

bool ValidateTimezone(const std::string& tz) {
    const std::string s = Trim(tz);
    if (s.empty()) return true;
    if (s.size() > 64) return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return false;
        switch (c) {
            case '"':
            case '\'':
            case '`':
            case ';':
            case '&':
            case '|':
            case '$':
            case '<':
            case '>':
            case '\\':
                return false;
            default:
                break;
        }
    }
    const std::string l = Lower(s);
    if (l == "local" || l == "system") return true;
    int off = 0;
    if (ParseFixedOffsetMinutes(s, off)) return true;
    if (FindIana(s) != nullptr) return true;
    if (IsPlausibleIanaName(s)) return true;
#ifdef _WIN32
    DYNAMIC_TIME_ZONE_INFORMATION dtzi{};
    if (LoadWindowsDynamicTz(s, dtzi)) return true;
#endif
    return false;
}

std::string TypedTimezoneError(const std::string& tz) {
    const std::string s = Trim(tz);
    bool ok = ValidateTimezone(s);
#ifdef _WIN32
    if (ok && IsPlausibleIanaName(s) && !FindIana(s)) ok = WindowsKnowsIana(s);
#endif
    return ok ? "" : "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
}

std::string EffectiveTimezone(const std::string& hostTz, const std::string& defaultRemoteTz) {
    const std::string h = Trim(hostTz);
    if (!h.empty()) {
        const std::string hl = Lower(h);
        if (hl == "local" || hl == "system") return "local";
        return ValidateTimezone(h) ? h : std::string();
    }
    const std::string d = Trim(defaultRemoteTz);
    if (!d.empty()) {
        const std::string dl = Lower(d);
        if (dl == "local" || dl == "system") return "local";
        return ValidateTimezone(d) ? d : std::string();
    }
    return {};
}

bool FormatUnixTimeInTimezone(int64_t unixSeconds, const std::string& tz, std::string& out, bool includeDate) {
    const std::string s = Trim(tz);
    const std::string l = Lower(s);

    int fixedMinutes = 0;
    if (!s.empty() && ParseFixedOffsetMinutes(s, fixedMinutes)) {
        return FormatOffsetTime(unixSeconds, fixedMinutes, includeDate, out);
    }

#ifdef _WIN32
    SYSTEMTIME utcSt{};
    if (!UnixToUtcSystemTime(unixSeconds, utcSt)) return false;

    if (s.empty() || l == "local" || l == "system") {
        SYSTEMTIME localSt{};
        if (!SystemTimeToTzSpecificLocalTime(nullptr, &utcSt, &localSt)) return false;
        return FormatCalendarParts(localSt.wYear, localSt.wMonth, localSt.wDay, localSt.wHour, localSt.wMinute,
                                   includeDate, out);
    }

    DYNAMIC_TIME_ZONE_INFORMATION dtzi{};
    if (const IanaEntry* e = FindIana(s)) {
        if (LoadWindowsDynamicTz(e->windowsName, dtzi)) {
            SYSTEMTIME localSt{};
            if (SystemTimeToTzSpecificLocalTimeEx(&dtzi, &utcSt, &localSt)) {
                return FormatCalendarParts(localSt.wYear, localSt.wMonth, localSt.wDay, localSt.wHour, localSt.wMinute,
                                           includeDate, out);
            }
        }
        return FormatOffsetTime(unixSeconds, e->stdOffsetMinutes, includeDate, out);
    }

    if (LoadWindowsDynamicTz(s, dtzi)) {
        SYSTEMTIME localSt{};
        if (SystemTimeToTzSpecificLocalTimeEx(&dtzi, &utcSt, &localSt)) {
            return FormatCalendarParts(localSt.wYear, localSt.wMonth, localSt.wDay, localSt.wHour, localSt.wMinute,
                                       includeDate, out);
        }
    }
    return false;
#else
    if (s.empty() || l == "local" || l == "system") {
        const std::time_t tt = static_cast<std::time_t>(unixSeconds);
        std::tm localTm{};
        if (!localtime_r(&tt, &localTm)) return false;
        return FormatCalendarParts(localTm.tm_year + 1900, localTm.tm_mon + 1, localTm.tm_mday, localTm.tm_hour,
                                   localTm.tm_min, includeDate, out);
    }
    if (const IanaEntry* e = FindIana(s)) {
        return FormatOffsetTime(unixSeconds, e->stdOffsetMinutes, includeDate, out);
    }
    return false;
#endif
}

std::string FormatTimezoneClockBadge(int64_t nowUnixSeconds, const std::string& tz) {
    const std::string s = Trim(tz);
    if (s.empty()) return {};
    const std::string l = Lower(s);
    std::string hhmm;
    if (!FormatUnixTimeInTimezone(nowUnixSeconds, s, hhmm, false)) {
        // Still display the configured timezone label even if the OS has no offset mapping for a rare IANA name.
        return ValidateTimezone(s) ? s : std::string();
    }
    if (l == "local" || l == "system") return hhmm + " Local";
    int fixedMinutes = 0;
    if (ParseFixedOffsetMinutes(s, fixedMinutes)) {
        if (fixedMinutes == 0) return hhmm + " UTC";
        const int absM = fixedMinutes < 0 ? -fixedMinutes : fixedMinutes;
        char buf[32];
        snprintf(buf, sizeof(buf), "%s UTC%c%02d:%02d", hhmm.c_str(), fixedMinutes < 0 ? '-' : '+', absM / 60,
                 absM % 60);
        return buf;
    }
    // Compact label for IANA names: "08:02 New_York" would lose context; keep full IANA or short city?
    // Keep the exact configured name (e.g. "08:02 America/New_York") so it is unambiguous.
    if (const IanaEntry* e = FindIana(s)) return hhmm + " " + e->iana;
    return hhmm + " " + s;
}

std::string FormatCurrentTimezoneBadge(const std::string& tz) {
    return FormatTimezoneClockBadge(static_cast<int64_t>(std::time(nullptr)), tz);
}

std::string PosixTzValue(const std::string& tz) {
    const std::string s = Trim(tz);
    if (s.empty()) return {};
    const std::string l = Lower(s);
    if (l == "local" || l == "system") return {};
    if (!ValidateTimezone(s)) return {};

    int fixedMinutes = 0;
    if (ParseFixedOffsetMinutes(s, fixedMinutes)) {
        if (fixedMinutes == 0) return "UTC0";
        // POSIX TZ sign is inverted relative to ISO UTC offset: UTC+09:30 -> UTC-9:30.
        const int posix = -fixedMinutes;
        const int absM = posix < 0 ? -posix : posix;
        char buf[24];
        if (absM % 60 == 0) {
            snprintf(buf, sizeof(buf), "UTC%c%d", posix < 0 ? '-' : '+', absM / 60);
        } else {
            snprintf(buf, sizeof(buf), "UTC%c%d:%02d", posix < 0 ? '-' : '+', absM / 60, absM % 60);
        }
        return buf;
    }
    if (const IanaEntry* e = FindIana(s)) return e->iana;
    if (IsPlausibleIanaName(s)) return s;
    return {};
}

std::string TimezoneForCloudRegion(const std::string& region) {
    std::string r = Lower(Trim(region));
    if (r.empty()) return {};
    // Strip trailing GCP zone letter (e.g. "us-central1-a" -> "us-central1").
    if (r.size() >= 3 && r[r.size() - 2] == '-' && std::isalpha(static_cast<unsigned char>(r.back()))) {
        if (std::isdigit(static_cast<unsigned char>(r[r.size() - 3]))) r = r.substr(0, r.size() - 2);
    }
    struct RegionTz {
        const char* prefix;
        const char* tz;
    };
    constexpr RegionTz kMap[] = {
        // AWS
        {"us-east-1", "America/New_York"},
        {"us-east-2", "America/New_York"},
        {"us-west-1", "America/Los_Angeles"},
        {"us-west-2", "America/Los_Angeles"},
        {"ca-central-1", "America/Toronto"},
        {"ca-west-1", "America/Vancouver"},
        {"sa-east-1", "America/Sao_Paulo"},
        {"eu-west-1", "Europe/Dublin"},
        {"eu-west-2", "Europe/London"},
        {"eu-west-3", "Europe/Paris"},
        {"eu-central-1", "Europe/Berlin"},
        {"eu-central-2", "Europe/Zurich"},
        {"eu-north-1", "Europe/Stockholm"},
        {"eu-south-1", "Europe/Rome"},
        {"eu-south-2", "Europe/Madrid"},
        {"me-central-1", "Asia/Dubai"},
        {"af-south-1", "Africa/Johannesburg"},
        {"ap-south-1", "Asia/Kolkata"},
        {"ap-south-2", "Asia/Kolkata"},
        {"ap-southeast-1", "Asia/Singapore"},
        {"ap-southeast-2", "Australia/Sydney"},
        {"ap-southeast-3", "Asia/Jakarta"},
        {"ap-southeast-4", "Australia/Melbourne"},
        {"ap-east-1", "Asia/Hong_Kong"},
        {"ap-northeast-1", "Asia/Tokyo"},
        {"ap-northeast-2", "Asia/Seoul"},
        {"ap-northeast-3", "Asia/Tokyo"},
        // Azure
        {"eastus", "America/New_York"},
        {"eastus2", "America/New_York"},
        {"centralus", "America/Chicago"},
        {"westus", "America/Los_Angeles"},
        {"westus2", "America/Los_Angeles"},
        {"westus3", "America/Phoenix"},
        {"canadacentral", "America/Toronto"},
        {"brazilsouth", "America/Sao_Paulo"},
        {"uksouth", "Europe/London"},
        {"ukwest", "Europe/London"},
        {"northeurope", "Europe/Dublin"},
        {"westeurope", "Europe/Amsterdam"},
        {"francecentral", "Europe/Paris"},
        {"germanywestcentral", "Europe/Berlin"},
        {"swedencentral", "Europe/Stockholm"},
        {"switzerlandnorth", "Europe/Zurich"},
        {"uaenorth", "Asia/Dubai"},
        {"southafricanorth", "Africa/Johannesburg"},
        {"centralindia", "Asia/Kolkata"},
        {"southeastasia", "Asia/Singapore"},
        {"eastasia", "Asia/Hong_Kong"},
        {"japaneast", "Asia/Tokyo"},
        {"koreacentral", "Asia/Seoul"},
        {"australiaeast", "Australia/Sydney"},
        {"australiasoutheast", "Australia/Melbourne"},
        {"australiacentral", "Australia/Sydney"},
        {"newzealandnorth", "Pacific/Auckland"},
        // GCP
        {"us-east1", "America/New_York"},
        {"us-east4", "America/New_York"},
        {"us-east5", "America/New_York"},
        {"us-central1", "America/Chicago"},
        {"us-west1", "America/Los_Angeles"},
        {"us-west2", "America/Los_Angeles"},
        {"us-west3", "America/Denver"},
        {"us-west4", "America/Los_Angeles"},
        {"northamerica-northeast1", "America/Toronto"},
        {"southamerica-east1", "America/Sao_Paulo"},
        {"europe-west1", "Europe/Brussels"},
        {"europe-west2", "Europe/London"},
        {"europe-west3", "Europe/Berlin"},
        {"europe-west4", "Europe/Amsterdam"},
        {"europe-west6", "Europe/Zurich"},
        {"europe-west9", "Europe/Paris"},
        {"europe-north1", "Europe/Helsinki"},
        {"me-central1", "Asia/Dubai"},
        {"africa-south1", "Africa/Johannesburg"},
        {"asia-south1", "Asia/Kolkata"},
        {"asia-southeast1", "Asia/Singapore"},
        {"asia-southeast2", "Asia/Jakarta"},
        {"asia-east2", "Asia/Hong_Kong"},
        {"asia-northeast1", "Asia/Tokyo"},
        {"asia-northeast3", "Asia/Seoul"},
        {"australia-southeast1", "Australia/Sydney"},
        {"australia-southeast2", "Australia/Melbourne"},
    };
    for (const RegionTz& item : kMap) {
        if (r == item.prefix) return item.tz;
    }
    return {};
}

const std::vector<std::string>& CommonTimezones() {
    // UTC, then every listed IANA name in alphabetical order (by region, then city).
    static const std::vector<std::string> kChoices = [] {
        std::vector<std::string> names;
        for (const IanaEntry& e : kIanaTable)
            if (e.listed && std::string(e.iana) != "UTC") names.emplace_back(e.iana);
        std::sort(names.begin(), names.end());
        names.insert(names.begin(), "UTC");
        return names;
    }();
    return kChoices;
}

}  // namespace tn
