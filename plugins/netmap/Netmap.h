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

struct App {
    Map map;
    std::vector<Controller> controllers;
    SnmpSettings snmp;
    bool showClients = true;  // those of controllers and switches that aren't in the host lookup list
    std::string status;
    bool refreshing = false;
};
App& TheApp();

void SetStatus(const std::string& text);
// The map was changed: it is drawn again, and saved shortly after.
void Changed();
// Takes over what has changed in the host lookup list, which other plugins add to.
void ReadLookupList();

void StartRefresh(const std::string& onlyController = std::string());
void StopRefresh();
void EditControllers(HWND owner);
void EditSnmp(HWND owner);

// The ports that answered on a device when it was last looked at, if that was with the address it has now and not long ago.
const std::vector<scan::OpenPort>* KnownPorts(const Device& device);
// Looks for them now: KnownPorts has them once `LookingForPorts` is false.
void LookForPorts(const Device& device);
bool LookingForPorts();
const std::vector<scan::Service>& Services();
// Opens a port of a device in the tab or window of the plugin it is for.
void OpenPort(int device, const scan::Choice& choice);

// --- Dialogs. False if cancelled.
bool ShowControllersDialog(HWND owner, std::vector<Controller>& controllers);
bool ShowSnmpDialog(HWND owner, SnmpSettings& settings);
bool ShowDeviceDialog(HWND owner, Device& device, bool isNew);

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
