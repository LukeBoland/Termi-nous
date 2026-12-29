// What the Network Map plugin's window and dialogs share: the map as it is, and what can be done with it. All of it is
// for the window's thread.
#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "Controllers.h"
#include "Map.h"
#include "Scan.h"
#include "Snmp.h"

namespace tn::netmap {

// The corners the legend can be in, as they are saved and as they are shown.
inline constexpr const char* kCorners[][2] = {{"topLeft", "Top left"}, {"topRight", "Top right"}, {"bottomLeft", "Bottom left"}, {"bottomRight", "Bottom right"}};

struct App {
    Map map;
    std::vector<Controller> controllers;
    SnmpSettings snmp;
    int legend = 3;           // the corner it is in: 0 and 1 at the top, 2 and 3 at the bottom, left before right
    bool showClients = true;  // those of controllers and switches that aren't in the host lookup list
    std::string status;
    bool refreshing = false;
    double refreshed = 0;  // when a source last answered, in seconds since 1970; 0 for never
};
App& TheApp();

void SetStatus(const std::string& text);
// The map was changed: it is drawn again, and saved shortly after.
void Changed();
// Takes over what has changed in the host lookup list, which other plugins add to.
void ReadLookupList();
// Puts what was set by hand for a device (its kind, MAC address and names of ports) in its host's record, and saves the map.
void SaveDetails(int device);

void StartRefresh(const std::string& onlyController = std::string());
void StopRefresh();
void EditControllers(HWND owner);
void EditSnmp(HWND owner);

// "26/12/2026 21:30", as Windows is set to write it.
std::string WhenText(double secondsSince1970);
// The ports that answered on a device when it was last looked at, if that was with the address it has now. Saved with the
// map. Good until the map changes.
const std::vector<scan::OpenPort>* KnownPorts(const Device& device);
// A port of a device: one that answered, one that a plugin has a host for, or both.
struct SavedPort {
    scan::Choice choice;  // its label is what the plugin calls it
    std::string host;     // as the plugin has it
};
struct DevicePort {
    scan::OpenPort port;
    std::vector<SavedPort> saved;
};
std::vector<DevicePort> PortsOf(const Device& device);  // in order
// Looks for them now: KnownPorts has them once `LookingForPorts` is false.
void LookForPorts(const Device& device);
bool LookingForPorts();
const std::vector<scan::Service>& Services();
// Puts a device's IP address on the clipboard, looking it up first (up to 2 seconds) if only its name is known.
void CopyAddress(int device);
// Opens a port of a device in the tab or window of the plugin it is for. `host`: as the plugin has it, if it has.
void OpenPort(int device, const scan::Choice& choice, const std::string& host = std::string());

// --- Dialogs. False if cancelled.
// How many of the plugin's boxes are open: its code can't be unloaded from under them.
inline int g_boxes = 0;
struct InBox {
    InBox() { ++g_boxes; }
    ~InBox() { --g_boxes; }
    InBox(const InBox&) = delete;
    InBox& operator=(const InBox&) = delete;
};

bool ShowControllersDialog(HWND owner, std::vector<Controller>& controllers);
bool ShowSnmpDialog(HWND owner, SnmpSettings& settings);
bool ShowDeviceDialog(HWND owner, Device& device, bool isNew);
// `mine` is what is set by hand, from `a` to `b`; `reported` is shown for what isn't.
// What the ports of a device are called; `found` is what each is without that.
bool ShowPortNamesDialog(HWND owner, const std::string& device, const std::map<int, std::string>& found, std::map<int, std::string>& names);
bool ShowConnectionDialog(HWND owner, const std::string& a, const std::string& b, const Link& reported, Link& mine);

// --- The map's window, for a pane.
class MapView {
public:
    MapView() = default;
    ~MapView();
    MapView(const MapView&) = delete;
    MapView& operator=(const MapView&) = delete;
    bool Create(HWND owner, std::string& error);
    HWND window() const;
    // Draws all the views again: what they show has changed.
    static void RedrawAll();
    static void UnregisterWindowClasses();

    struct State;  // for MapView.cpp alone

private:
    State* state_ = nullptr;
};

}  // namespace tn::netmap
