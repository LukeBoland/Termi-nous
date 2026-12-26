// The Python plugin's logic that needs no Windows calls: what an install is called, its command line, its id, the
// order they are listed in, and reading what was found in WSL. Finding the installs is in PythonPlugin.cpp.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace tn::python {

// Where an install came from, which says how it's named and started.
enum class Source {
    PythonOrg,  // registered by python.org's installer (PythonCore in the registry)
    Store,      // the Microsoft Store's
    Registered, // registered by another company (PEP 514), such as Anaconda or uv
    Conda,      // a conda environment (base or another)
    Pyenv,      // pyenv-win
    Uv,         // uv's own folder of Pythons
    Manager,    // the Python install manager (pymanager)
    Scoop,
    Path,       // python.exe found on the PATH
    Wsl,        // inside a WSL distribution
};

struct Install {
    Source source = Source::Path;
    std::string version;  // such as "3.12.10", or "3.12", or "" when it couldn't be read
    std::string detail;   // the conda environment, the company, or the WSL distribution
    std::string exe;      // Windows: the python.exe to run (UTF-8). WSL: its path inside the distribution
    std::string envRoot;  // conda: the environment's folder, put on the PATH as conda's activation does
    bool bits32 = false;
    bool freeThreaded = false;
    std::string icon;     // an .ico or .png beside it, or ""
    // Filled in by Finish:
    std::string id, name, sessionName, commandLine;
};

// "3.12.10" compared as numbers, part by part; a missing part counts as less ("3.12" < "3.12.0").
int CompareVersions(const std::string& a, const std::string& b);

// Whether a program is 32-bit x86, from its PE header in the file's first `size` bytes.
bool Is32BitExe(const unsigned char* head, size_t size);

// A version as Python prints it ("Python 3.12.3", "Python 2.7.18"), or found in a folder's name ("3.12.10",
// "cpython-3.12.10-windows-x86_64-none", "python-3.11.5-h955ad1f_0.json"): the first run of digits and dots that
// starts with a digit and has a dot in it, or "".
std::string VersionIn(const std::string& text);

// The Microsoft Store package's family name from its folder under Program Files\WindowsApps, such as
// "PythonSoftwareFoundation.Python.3.12_3.12.2800.0_x64__qbz5n2kfra8p0" -> "PythonSoftwareFoundation.Python.3.12_qbz5n2kfra8p0",
// or "" if it isn't one. The app's alias, which can be run, is %LOCALAPPDATA%\Microsoft\WindowsApps\<family>\python.exe.
std::string StoreFamily(const std::string& packageFolder);

// A WSL distribution's name as one can be (letters, digits, ".", "_" and "-", at most 64), and a path inside it that
// may go on a command line (a "/" first, then letters, digits and "/._+-", at most 200).
bool IsDistroName(const std::string& name);
bool IsWslPath(const std::string& path);

// The shell command run in each WSL distribution (with sh -lc): prints "tn-python <version> <path>" for each Python 3
// it finds, once per program (python3 is usually a link to python3.12, shown once).
std::string WslProbeCommand();
// Its lines read back: (version, path) pairs, other lines (a greeting) and unsafe paths left out.
std::vector<std::pair<std::string, std::string>> ParseWslProbe(const std::string& output);

// The conda environments listed in ~/.conda/environments.txt: one folder a line, blank lines and comments left out.
std::vector<std::string> ParseCondaEnvironments(const std::string& text);

// The command line that starts it: Python's interactive prompt. A conda environment's goes through cmd.exe, to put its
// folders on the PATH first; "" if its folder can't go on a cmd.exe line safely (it then starts as a plain Python).
std::string CondaCommandLine(const std::string& envRoot, const std::string& envName, const std::string& exe);
std::string CommandLine(const Install& i);

// Names, ids and command lines given, and the list put in order: Windows first, newest version first; then WSL by
// distribution, newest first. Two with one name are told apart by their folder.
void Finish(std::vector<Install>& installs);

// A short, stable id from a path or other text (64-bit FNV-1a, in hex), for profile ids.
std::string Hash(const std::string& text);

}  // namespace tn::python
