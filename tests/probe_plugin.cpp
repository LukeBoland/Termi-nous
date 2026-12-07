// A plugin that does nothing but keep the host API it is given, for plugin_contract_tests.cpp to call Termi-nous's
// side of the plugin API (PluginManager) with null pointers and small buffers.
#include "../include/TermiNousPlugin.h"

namespace {

const TnHostApi* g_host = nullptr;

int Load(const TnHostApi* host, char*, size_t) {
    g_host = host;
    return 1;
}

void Unload() { g_host = nullptr; }

const TnPlugin kPlugin = {TN_PLUGIN_API_VERSION, "probe", "Probe", "Keeps the host API, for tests.", "1.0", Load,
                          nullptr, Unload};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
extern "C" TN_PLUGIN_EXPORT const TnHostApi* ProbeHost(void) { return g_host; }
