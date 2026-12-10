#include "SerialConfig.h"

#include "Timezone.h"

#include <algorithm>
#include <cctype>

namespace tn {

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

bool IsPortName(const std::string& port) {
    return !port.empty() && port.size() <= 32 && std::all_of(port.begin(), port.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
    });
}

std::string ValidateSerial(const SerialPreset& p) {
    auto oneOf = [](const std::string& v, std::initializer_list<const char*> allowed) {
        return std::any_of(allowed.begin(), allowed.end(), [&](const char* a) { return v == a; });
    };
    const SerialSettings& s = p.serial;
    if (p.name.empty()) return "Enter a name.";
    if (p.name.size() > 100 || std::any_of(p.name.begin(), p.name.end(),
                                           [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }))
        return "The name is too long or has characters that can't be used.";
    if (!s.port.empty() && !IsPortName(s.port)) return "The port must be a name such as COM3, or asked for each time.";
    if (s.baudRate < 1 || s.baudRate > 20000000) return "Enter the speed in baud, such as 9600 or 115200.";
    if (s.dataBits < 5 || s.dataBits > 8) return "There must be 5 to 8 data bits.";
    if (!oneOf(s.parity, {"none", "odd", "even", "mark", "space"})) return "Unknown parity: " + s.parity;
    if (!oneOf(s.stopBits, {"1", "1.5", "2"})) return "Unknown stop bits: " + s.stopBits;
    if (!oneOf(s.flowControl, {"none", "xonxoff", "rtscts", "dtrdsr"})) return "Unknown flow control: " + s.flowControl;
    if (!oneOf(s.newline, {"cr", "lf", "crlf"})) return "Unknown newline: " + s.newline;
    if (s.charDelayMs < 0 || s.charDelayMs > 1000 || s.lineDelayMs < 0 || s.lineDelayMs > 10000)
        return "The delays can be up to 1000 ms per character and 10000 ms per line.";
    if (!ValidateTimezone(p.timezone)) return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

SerialSettings SerialFromJson(const Json& j, SerialSettings s) {
    s.port = j["port"].asString(s.port);
    s.baudRate = j["baudRate"].asInt(s.baudRate);
    s.dataBits = j["dataBits"].asInt(s.dataBits);
    s.parity = Lower(j["parity"].asString(s.parity));
    s.stopBits = j["stopBits"].isNumber() ? (j["stopBits"].asNumber() == 1.5 ? "1.5" : std::to_string(j["stopBits"].asInt()))
                                          : j["stopBits"].asString(s.stopBits);
    s.flowControl = Lower(j["flowControl"].asString(s.flowControl));
    s.charDelayMs = j["charDelayMs"].asInt(s.charDelayMs);
    s.lineDelayMs = j["lineDelayMs"].asInt(s.lineDelayMs);
    s.localEcho = j["localEcho"].asBool(s.localEcho);
    s.newline = Lower(j["newline"].asString(s.newline));
    return s;
}

Json SerialToJson(const SerialPreset& p) {
    const SerialSettings& s = p.serial;
    Json j = Json::MakeObject();
    j.set("name", p.name);
    if (!s.port.empty()) j.set("port", s.port);
    j.set("baudRate", s.baudRate);
    j.set("dataBits", s.dataBits);
    j.set("parity", s.parity);
    j.set("stopBits", s.stopBits);
    j.set("flowControl", s.flowControl);
    j.set("charDelayMs", s.charDelayMs);
    j.set("lineDelayMs", s.lineDelayMs);
    j.set("localEcho", s.localEcho);
    j.set("newline", s.newline);
    if (p.production) j.set("production", true);
    if (!p.timezone.empty()) j.set("timezone", p.timezone);
    return j;
}

std::string DescribeSerial(const SerialSettings& s) {
    const char parity = s.parity.empty() ? 'N' : static_cast<char>(std::toupper(static_cast<unsigned char>(s.parity[0])));
    return std::to_string(s.baudRate) + " " + std::to_string(s.dataBits) + parity + s.stopBits;
}

std::vector<SerialPreset> LoadSerialPresets(const Json& root, std::vector<std::string>* warnings) {
    std::vector<SerialPreset> out;
    auto add = [&](SerialPreset preset, const char* what) {
        std::string error = ValidateSerial(preset);
        for (const SerialPreset& other : out)
            if (error.empty() && other.name == preset.name) error = "The name is used more than once.";
        if (!error.empty()) {
            if (warnings) warnings->push_back(std::string(what) + " " + preset.name + " was skipped: " + error);
            return;
        }
        out.push_back(std::move(preset));
    };
    const Json& ports = root["serialPorts"];
    for (size_t i = 0; ports.isArray() && i < ports.size(); ++i) {
        SerialPreset p;
        p.name = ports.at(i)["name"].asString();
        p.serial = SerialFromJson(ports.at(i), p.serial);
        p.production = ports.at(i)["production"].asBool(false);
        p.timezone = ports.at(i)["timezone"].asString();
        add(p, "Serial port");
    }
    // Profiles written by hand: their "serial" object, named as the profile is, less any "Serial: " at the front.
    const Json& profiles = root["profiles"];
    for (size_t i = 0; profiles.isArray() && i < profiles.size(); ++i) {
        const Json& j = profiles.at(i);
        if (Lower(j["type"].asString()) != "serial" || j["hidden"].asBool(false)) continue;
        SerialPreset p;
        p.name = j["name"].asString("Serial");
        if (p.name.rfind("Serial: ", 0) == 0) p.name = p.name.substr(8);
        p.serial = SerialFromJson(j["serial"], SerialSettings{});
        p.production = j["production"].asBool(false);
        p.timezone = j["timezone"].asString();
        add(p, "Serial profile");
    }
    return out;
}

}  // namespace tn
