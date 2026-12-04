#include "DosBox.h"

#include <algorithm>
#include <cctype>

namespace tn::dosbox {

namespace {

bool HasControl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == '"'; });
}

// DOSBox's MOUNT takes the path in double quotes, so a path can't hold one (nor can a Windows path).
std::string DosQuoted(const std::string& path) { return "\"" + path + "\""; }

}  // namespace

bool IsEmulatorId(const std::string& id) {
    return !id.empty() && id.size() <= 40 && std::all_of(id.begin(), id.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
    });
}

std::vector<CustomEmulator> ParseEmulators(const Json& list, std::vector<std::string>* warnings) {
    std::vector<CustomEmulator> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const Json& j = list.at(i);
        CustomEmulator e{j["id"].asString(), j["name"].asString(), j["path"].asString()};
        if (e.name.empty()) e.name = e.id;
        std::string problem;
        if (!IsEmulatorId(e.id)) problem = "its id must be a word of letters, digits, - and _";
        else if (e.path.empty() || HasControl(e.path)) problem = "its path is missing or can't be used";
        else if (std::any_of(out.begin(), out.end(), [&](const CustomEmulator& o) { return o.id == e.id; }))
            problem = "the id is used more than once";
        if (!problem.empty()) {
            if (warnings) warnings->push_back("DOSBox emulator " + e.id + " was skipped: " + problem);
            continue;
        }
        out.push_back(e);
    }
    return out;
}

std::vector<Game> ParseGames(const Json& games, std::vector<std::string>* warnings) {
    std::vector<Game> out;
    auto warn = [&](const std::string& text) {
        if (warnings) warnings->push_back(text);
    };
    for (size_t i = 0; games.isArray() && i < games.size(); ++i) {
        const Json& j = games.at(i);
        Game g;
        g.name = j["name"].asString();
        g.folder = j["folder"].asString();
        g.conf = j["conf"].asString();
        g.emulator = j["emulator"].asString();
        g.exitAfter = j["exitAfter"].asBool(false);
        std::string problem;
        if (g.name.empty()) problem = "it has no name";
        else if (g.folder.empty()) problem = "it has no folder";
        else if (HasControl(g.folder) || HasControl(g.conf)) problem = "a path has characters that can't be used";
        else if (!IsEmulatorId(g.emulator) && !g.emulator.empty())
            problem = "the emulator must be \"staging\", \"x\", \"dosbox\" or the id of one in \"emulators\"";
        for (size_t k = 0; problem.empty() && j["commands"].isArray() && k < j["commands"].size(); ++k) {
            const std::string c = j["commands"].at(k).asString();
            if (c.empty() || HasControl(c)) problem = "a command is empty or has characters that can't be used";
            else g.commands.push_back(c);
        }
        for (size_t k = 0; problem.empty() && j["mounts"].isArray() && k < j["mounts"].size(); ++k) {
            const Json& m = j["mounts"].at(k);
            Mount mount;
            const std::string drive = m["drive"].asString();
            mount.path = m["path"].asString();
            mount.type = m["type"].asString("dir");
            if (drive.size() != 1 || !std::isalpha(static_cast<unsigned char>(drive[0])))
                problem = "a mount's drive must be one letter";
            else if (std::toupper(static_cast<unsigned char>(drive[0])) == 'C') problem = "C: is the game's own folder";
            else if (mount.path.empty() || HasControl(mount.path)) problem = "a mount's path is missing or can't be used";
            else if (mount.type != "dir" && mount.type != "cdrom" && mount.type != "iso")
                problem = "a mount's type must be \"dir\", \"cdrom\" or \"iso\"";
            mount.drive = static_cast<char>(std::toupper(static_cast<unsigned char>(drive.empty() ? 'D' : drive[0])));
            if (problem.empty()) g.mounts.push_back(mount);
        }
        if (problem.empty() && std::any_of(out.begin(), out.end(), [&](const Game& o) { return o.name == g.name; }))
            problem = "the name is used more than once";
        if (!problem.empty()) {
            warn("DOSBox game " + (g.name.empty() ? std::string("without a name") : g.name) + " was skipped: " + problem);
            continue;
        }
        out.push_back(g);
    }
    return out;
}

std::string QuoteArgument(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos) return arg;
    // Backslashes are doubled only where a quote follows them; quotes are escaped.
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') out.append(backslashes * 2 + 1, '\\');
        else out.append(backslashes, '\\');
        backslashes = 0;
        out += c;
    }
    out.append(backslashes * 2, '\\');
    return out + "\"";
}

std::string DosBoxArguments(const std::string& folder, const std::string& conf, const std::vector<Mount>& mounts,
                            const std::vector<std::string>& commands, bool exitAfter) {
    std::string args;
    auto add = [&](const std::string& a) { args += (args.empty() ? "" : " ") + QuoteArgument(a); };
    if (!conf.empty()) {
        add("-conf");
        add(conf);
    }
    auto command = [&](const std::string& c) {
        add("-c");
        add(c);
    };
    command("mount c " + DosQuoted(folder));
    for (const Mount& m : mounts) {
        const std::string drive(1, m.drive);
        if (m.type == "iso") command("imgmount " + drive + " " + DosQuoted(m.path) + " -t iso");
        else if (m.type == "cdrom") command("mount " + drive + " " + DosQuoted(m.path) + " -t cdrom");
        else command("mount " + drive + " " + DosQuoted(m.path));
    }
    command("c:");
    for (const std::string& c : commands) command(c);
    if (exitAfter) command("exit");
    return args;
}

}  // namespace tn::dosbox
