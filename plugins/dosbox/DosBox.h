// The DOSBox plugin's workings that don't need Windows: the games saved in settings.json, and DOSBox's command line.
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn::dosbox {

// A drive to mount besides C:, such as a CD image.
struct Mount {
    char drive = 'D';
    std::string path;
    std::string type;  // "dir" (a folder), "cdrom" (a folder as a CD-ROM drive) or "iso" (an image)
    bool operator==(const Mount&) const = default;
};

// A program or game saved under "dosbox": {"games": [...]}, started in DOSBox with its own folder as C:.
struct Game {
    std::string name;
    std::string folder;    // mounted as C:
    std::string conf;      // a DOSBox configuration file, or ""
    std::string emulator;  // "staging", "x", "dosbox", a custom one's id, or "" for the first one found
    std::vector<Mount> mounts;
    std::vector<std::string> commands;  // run in order once C: is the current drive, such as "KEEN1"
    bool exitAfter = false;             // close DOSBox when the last command ends
    bool operator==(const Game&) const = default;
};

// A DOSBox the plugin doesn't find by itself, such as a portable copy: "dosbox": {"emulators": [{"id", "name",
// "path"}]}. Games name it by its id.
struct CustomEmulator {
    std::string id, name, path;
    bool operator==(const CustomEmulator&) const = default;
};
bool IsEmulatorId(const std::string& id);
std::vector<CustomEmulator> ParseEmulators(const Json& list, std::vector<std::string>* warnings);

// Reads the games, leaving out (with a warning) any that can't be started.
std::vector<Game> ParseGames(const Json& games, std::vector<std::string>* warnings);

// One argument quoted as Windows programs (the C runtime) read their command lines back.
std::string QuoteArgument(const std::string& arg);

// The arguments after the program's name: the configuration file, then -c commands that mount `folder` as C: and the
// other drives, change to C:, and run `commands`, ending with "exit" if `exitAfter`.
std::string DosBoxArguments(const std::string& folder, const std::string& conf, const std::vector<Mount>& mounts,
                            const std::vector<std::string>& commands, bool exitAfter);

}  // namespace tn::dosbox
