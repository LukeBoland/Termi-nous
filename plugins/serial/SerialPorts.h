// The serial ports this computer has.
#pragma once

#include <string>
#include <vector>

namespace tn {

struct SerialPortInfo {
    std::string name;         // e.g. "COM3"
    std::string description;  // e.g. "USB Serial Device", if known
};

// In numeric order.
std::vector<SerialPortInfo> EnumerateSerialPorts();

}  // namespace tn
