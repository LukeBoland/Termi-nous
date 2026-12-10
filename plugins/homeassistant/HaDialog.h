// Home Assistant Dashboards management dialog and REST API Quick Control dialog.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "HaCore.h"

namespace tn::ha {

// Opens the modal Home Assistant Dashboards list dialog. If `addOne` is true, immediately opens the Add editor.
bool EditHaDashboards(HWND owner, std::vector<HaDashboard>& dashboards, bool addOne);

// Prompts for an ad-hoc Home Assistant URL when opening a quick one-off dashboard.
bool AskHaUrl(HWND owner, std::string& url);

// Opens the modal Quick Control dialog to view and control entities via Home Assistant's REST API.
void ShowHaQuickControl(HWND owner, const HaDashboard& dashboard, const std::string& bearerToken);

}  // namespace tn::ha
