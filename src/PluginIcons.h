// Resource IDs for built-in plugin and Settings tab icons embedded in Termi-nous.rc.
#pragma once

#include <cctype>
#include <string>

namespace tn {

// Keep numeric IDs > 1 so ID 1 stays Termi-nous.ico (the application icon Windows Explorer picks).
inline constexpr unsigned kIconIdApp = 1;

inline constexpr unsigned kIconIdTabGeneral = 101;
inline constexpr unsigned kIconIdTabShortcuts = 102;
inline constexpr unsigned kIconIdTabPlugins = 103;
inline constexpr unsigned kIconIdTabAbout = 104;

inline constexpr unsigned kIconIdSecPowerShell = 105;
inline constexpr unsigned kIconIdSecCmd = 106;
inline constexpr unsigned kIconIdSecWsl = 107;

inline constexpr unsigned kIconIdPluginAgents = 110;
inline constexpr unsigned kIconIdPluginAssistant = 111;
inline constexpr unsigned kIconIdPluginCloud = 112;
inline constexpr unsigned kIconIdPluginContainers = 113;
inline constexpr unsigned kIconIdPluginDosBox = 114;
inline constexpr unsigned kIconIdPluginEverything = 115;
inline constexpr unsigned kIconIdPluginFtp = 116;
inline constexpr unsigned kIconIdPluginGitBash = 117;
inline constexpr unsigned kIconIdPluginWebConsoles = 118;
inline constexpr unsigned kIconIdPluginInspector = 119;
inline constexpr unsigned kIconIdPluginRcon = 120;
inline constexpr unsigned kIconIdPluginRdp = 121;
inline constexpr unsigned kIconIdPluginSerial = 122;
inline constexpr unsigned kIconIdPluginSsh = 123;
inline constexpr unsigned kIconIdPluginTelnet = 124;
inline constexpr unsigned kIconIdPluginTftp = 125;
inline constexpr unsigned kIconIdPluginVault = 126;
inline constexpr unsigned kIconIdPluginVnc = 127;
inline constexpr unsigned kIconIdPluginPython = 128;
inline constexpr unsigned kIconIdPluginScanner = 129;
inline constexpr unsigned kIconIdPluginNetmap = 130;

inline unsigned PluginIconResourceId(const std::string& pluginId) {
    if (pluginId == "agents") return kIconIdPluginAgents;
    if (pluginId == "assistant") return kIconIdPluginAssistant;
    if (pluginId == "cloud") return kIconIdPluginCloud;
    if (pluginId == "containers") return kIconIdPluginContainers;
    if (pluginId == "dosbox") return kIconIdPluginDosBox;
    if (pluginId == "everything") return kIconIdPluginEverything;
    if (pluginId == "ftp") return kIconIdPluginFtp;
    if (pluginId == "gitbash") return kIconIdPluginGitBash;
    if (pluginId == "webconsoles") return kIconIdPluginWebConsoles;
    if (pluginId == "inspector") return kIconIdPluginInspector;
    if (pluginId == "rcon") return kIconIdPluginRcon;
    if (pluginId == "rdp") return kIconIdPluginRdp;
    if (pluginId == "serial") return kIconIdPluginSerial;
    if (pluginId == "ssh") return kIconIdPluginSsh;
    if (pluginId == "telnet") return kIconIdPluginTelnet;
    if (pluginId == "tftp") return kIconIdPluginTftp;
    if (pluginId == "vault") return kIconIdPluginVault;
    if (pluginId == "vnc") return kIconIdPluginVnc;
    if (pluginId == "python") return kIconIdPluginPython;
    if (pluginId == "scanner") return kIconIdPluginScanner;
    if (pluginId == "netmap") return kIconIdPluginNetmap;
    return kIconIdTabPlugins;  // generic fallback icon for third-party plugins
}

inline unsigned SectionIconResourceId(const std::string& sectionName) {
    std::string lower;
    lower.reserve(sectionName.size());
    for (char c : sectionName) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "powershell") return kIconIdSecPowerShell;
    if (lower == "command prompt" || lower == "cmd") return kIconIdSecCmd;
    if (lower == "wsl" || lower == "linux") return kIconIdSecWsl;
    if (lower == "ai agents" || lower == "agents") return kIconIdPluginAgents;
    if (lower == "assistant" || lower == "ai assistant") return kIconIdPluginAssistant;
    if (lower == "cloud & vms" || lower == "cloud") return kIconIdPluginCloud;
    if (lower == "containers" || lower == "docker") return kIconIdPluginContainers;
    if (lower == "dosbox") return kIconIdPluginDosBox;
    if (lower == "everything") return kIconIdPluginEverything;
    if (lower == "ftp" || lower == "sftp") return kIconIdPluginFtp;
    if (lower == "git bash" || lower == "git") return kIconIdPluginGitBash;
    if (lower == "web consoles" || lower == "webconsoles") return kIconIdPluginWebConsoles;
    if (lower == "inspector") return kIconIdPluginInspector;
    if (lower == "rcon") return kIconIdPluginRcon;
    if (lower == "rdp") return kIconIdPluginRdp;
    if (lower == "serial") return kIconIdPluginSerial;
    if (lower == "ssh") return kIconIdPluginSsh;
    if (lower == "telnet") return kIconIdPluginTelnet;
    if (lower == "tftp") return kIconIdPluginTftp;
    if (lower == "vault") return kIconIdPluginVault;
    if (lower == "vnc") return kIconIdPluginVnc;
    if (lower == "python") return kIconIdPluginPython;
    if (lower == "network map") return kIconIdPluginNetmap;
    return kIconIdApp;  // crisp Termi-nous terminal icon for custom sections
}

}  // namespace tn
