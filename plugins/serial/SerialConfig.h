// Serial port configurations: what they hold, checking them, and reading and writing them in settings.json.
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn {

struct SerialSettings {
    std::string port = "COM1";
    int baudRate = 115200;
    int dataBits = 8;
    std::string parity = "none";       // none, odd, even, mark, space
    std::string stopBits = "1";        // 1, 1.5, 2
    std::string flowControl = "none";  // none, xonxoff, rtscts, dtrdsr
    int charDelayMs = 0;
    int lineDelayMs = 0;
    bool localEcho = false;
    std::string newline = "cr";        // what Enter sends: cr, lf, crlf

    bool operator==(const SerialSettings& o) const {
        return port == o.port && baudRate == o.baudRate && dataBits == o.dataBits && parity == o.parity &&
               stopBits == o.stopBits && flowControl == o.flowControl && charDelayMs == o.charDelayMs &&
               lineDelayMs == o.lineDelayMs && localEcho == o.localEcho && newline == o.newline;
    }
};

// A configuration saved by name. Without a port, it asks for one each time.
struct SerialPreset {
    std::string name;
    SerialSettings serial;
    bool production = false;
    std::string timezone;

    SerialPreset() { serial.port.clear(); }
    bool operator==(const SerialPreset& o) const {
        return name == o.name && serial == o.serial && production == o.production && timezone == o.timezone;
    }
};

bool IsPortName(const std::string& port);
// Why a configuration can't be used, or nothing if it can.
std::string ValidateSerial(const SerialPreset& preset);
SerialSettings SerialFromJson(const Json& j, SerialSettings defaults = {});
Json SerialToJson(const SerialPreset& preset);
// The usual shorthand, e.g. "115200 8N1".
std::string DescribeSerial(const SerialSettings& serial);

// The configurations in settings.json: its "serialPorts", then any profiles of "type": "serial" written by hand, as
// earlier versions allowed. Those that can't be used are left out, with why in `warnings`.
std::vector<SerialPreset> LoadSerialPresets(const Json& root, std::vector<std::string>* warnings = nullptr);

}  // namespace tn
