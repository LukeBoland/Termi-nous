# Plugin API

How to write a plugin for Termi-nous, and every function, structure and constant of the interface. It describes **API version 13**, declared in [include/TermiNousPlugin.h](../include/TermiNousPlugin.h). [Plugins](plugins.md) lists the 21 that come with Termi-nous, whose source is the best set of larger examples.

- [What a plugin is](#what-a-plugin-is)
- [A first plugin](#a-first-plugin)
- [The rules](#the-rules)
- [Loading and unloading](#loading-and-unloading)
- [What a plugin offers: TnPlugin](#what-a-plugin-offers-tnplugin)
- [What Termi-nous offers: TnHostApi](#what-termi-nous-offers-tnhostapi)
- [Structures](#structures)
- [Constants](#constants)
- [How to do common things](#how-to-do-common-things)
- [C++ helpers: PluginKit.h](#c-helpers-pluginkith)
- [Testing a plugin](#testing-a-plugin)
- [Version history](#version-history)

## What a plugin is

A plugin is a 64-bit Windows DLL in the `plugins` folder next to `Termi-nous.exe`. It exports one C function:

```c
const TnPlugin* TnGetPlugin(void);
```

The table it returns, a `TnPlugin`, says who the plugin is and holds the functions Termi-nous calls to ask what it has: tabs, profiles, menu rows, commands, settings. When the plugin loads it is given another table, a `TnHostApi`, with what it can ask of Termi-nous. The interface is plain C, so any language that can make a DLL with C functions will do.

A plugin runs inside Termi-nous with your rights. It isn't sandboxed, so only install plugins you trust.

## A first plugin

This one adds a *Hello* tab with a session that repeats what you type in capitals, and a command in the command palette. It needs only the header:

```cpp
// hello.cpp
#include "TermiNousPlugin.h"

#include <cctype>
#include <cstdio>
#include <string>

namespace {

const TnHostApi* g_host = nullptr;

int Load(const TnHostApi* host, char*, size_t) {
    g_host = host;
    return 1;
}

void Unload() { g_host = nullptr; }

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;
    const TnSection section{"Hello", 0x2E86DE, "Nothing to start"};
    add(context, &section);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;
    TnProfile profile{};
    profile.id = "echo";
    profile.name = "Echo in capitals";
    profile.section = "Hello";
    profile.kind = "local";
    profile.color = 0x2E86DE;
    profile.sessionName = "Echo";
    profile.flags = TN_PROFILE_PLUGIN_SESSION;  // OpenSession runs it, not a command line
    add(context, &profile);
}

// One open session. `io` is copied: the pointer OpenSession gets is only good until it returns.
struct Echo {
    TnSessionIo io;
};

void Say(Echo* echo, const std::string& text) { echo->io.Output(echo->io.context, text.data(), text.size()); }

void Write(void* self, const char* data, size_t size) {
    auto* echo = static_cast<Echo*>(self);
    if (!echo || !data) return;
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] == 4) {  // Ctrl+D
            Say(echo, out + "\r\nBye.\r\n");
            echo->io.Exited(echo->io.context, 0);
            return;
        }
        if (data[i] == '\r') out += "\r\n";
        else out += static_cast<char>(std::toupper(static_cast<unsigned char>(data[i])));
    }
    Say(echo, out);
}

void Resize(void*, int, int) {}

void Close(void* self) { delete static_cast<Echo*>(self); }

int OpenSession(const char* profileId, const char*, int, int, const TnSessionIo* io, TnSession* session, char* error,
                size_t errorSize) {
    if (!profileId || !io || !session || std::string(profileId) != "echo") {
        if (error && errorSize) std::snprintf(error, errorSize, "There is no such session.");
        return 0;
    }
    auto* echo = new Echo{*io};
    *session = {echo, Write, Resize, Close};
    Say(echo, "Type something. Ctrl+D ends it.\r\n");
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;
    const TnCommand command{"greet", "Say Hello", nullptr};
    add(context, &command);
}

void RunCommand(const char* id) {
    if (id && g_host && std::string(id) == "greet") g_host->ShowBanner(g_host->host, "Hello from a plugin!", 4000);
}

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) {
    static const TnPlugin plugin = [] {
        TnPlugin p{};  // everything not set stays null, which means "doesn't do that"
        p.apiVersion = TN_PLUGIN_API_VERSION;
        p.id = "hello";
        p.name = "Hello";
        p.description = "An example plugin.";
        p.version = "1.0";
        p.Load = Load;
        p.Unload = Unload;
        p.Sections = Sections;
        p.Profiles = Profiles;
        p.OpenSession = OpenSession;
        p.Commands = Commands;
        p.RunCommand = RunCommand;
        return p;
    }();
    return &plugin;
}
```

To build and try it:

1. In an *x64 Native Tools Command Prompt for VS*, with Termi-nous' `include` folder at hand:

   ```bat
   cl /nologo /std:c++20 /EHsc /MT /LD /I include hello.cpp /Fe:hello.dll
   ```

2. Exit Termi-nous, copy `hello.dll` into its `plugins` folder, and start it again. New files in the folder are only looked for at the start. A copy installed by the installer is in Program Files, so that needs administrator rights; a portable copy doesn't.
3. The *Hello* tab is on the bar, *Say Hello* is in the command palette (`Ctrl+Shift+P`), and *Hello* is in **Settings > Plugins**.

If it doesn't show, **Settings > Plugins** and the [error log](passwords-and-logs.md#error-log) say why.

## The rules

- **Strings** are UTF-8 and end in a NUL, except `ProgramPath`, which is UTF-16. A pointer passed in a call is only good until that call returns, in both directions: copy what you want to keep. That includes the `TnSessionIo` given to `OpenSession`. The exceptions are the `TnHostApi` given to `Load`, which is good until `Unload` returns, and the `TnPlugin` you return, which must stay good while the DLL is loaded.
- **Lists** are handed over one item at a time through an `add` callback, called with the `context` that came with it. Neither side frees the other's memory.
- **Threads:** Termi-nous calls a plugin only on its window's thread, and a plugin may call `TnHostApi` only on that thread. The one exception is `TnSessionIo`, which any thread may call. Hand results from your own threads to the window's thread first, for example with `PostMessage` to a message-only window of your own.
- **Don't block.** The window's thread draws every terminal. Do anything slow on a thread of your own.
- **Everything optional may be null,** in both directions. Leave out the functions your plugin doesn't need.
- **Nulls and small buffers:** a function given a null string or callback it needs does nothing, and returns 0 (`ReadSecret` returns -1). One given a buffer writes no more than its size, and ends what it writes with a NUL.
- **Results:** functions returning `int` return 1 for done and 0 for not, with the reason in `error` or `why`, unless their description says otherwise. Write reasons for the user: they are shown as they are. The buffers Termi-nous gives for them hold 512 bytes.
- **Exceptions** shouldn't leave a plugin. If a C++ exception does, Termi-nous logs it, says so and carries on. A crash, such as a bad pointer, still ends Termi-nous, and so does an exception on a thread of your own.

## Loading and unloading

1. When Termi-nous starts, it looks at each `.dll` in `plugins`, in order of name: it loads the file, calls `TnGetPlugin`, reads `id`, `name`, `description`, `version` and `apiVersion`, and frees it again. So `TnGetPlugin` must do nothing but return the table: no threads, no windows.
2. A DLL without `TnGetPlugin`, or with an `id` another one already has, is left out. One whose `apiVersion` isn't **exactly** the one Termi-nous was built with isn't loaded, and Settings says it was made for another version. Rebuild plugins for each new API version.
3. Each plugin that isn't turned off (`disabledPlugins` in [settings.json](settings.md#settingsjson)) is loaded and its `Load` is called. If that returns 0, the plugin is let go and its reason is shown in Settings.
4. While it is loaded, Termi-nous asks for its `Sections`, `Profiles`, `SectionMenu` and `Commands` whenever it needs them. Call `ContributionsChanged` when they change by themselves.
5. When the user turns it off, `CanUnload` can refuse. Then `Unload` is called, and the DLL is freed. At exit, `Unload` is called without asking `CanUnload`.

After `Unload` returns, nothing of the plugin may still run: no threads, windows, timers, hooks, registered window classes or callbacks. Otherwise Windows runs code that is no longer there, and Termi-nous crashes.

A DLL that yours needs is found next to it in `plugins`, in Termi-nous' own folder and in System32, not through the `PATH`.

## What a plugin offers: TnPlugin

`TnPlugin` is what `TnGetPlugin` returns (its type is `TnGetPluginFunction`). Start from a zeroed structure and fill in what you need.

### Who it is

| Field | Meaning |
|---|---|
| `apiVersion` | `TN_PLUGIN_API_VERSION`. |
| `id` | Short, lower case and unique, such as `"ssh"`. It begins the names of its commands (`ssh.toggleFileSidebar`), and names its help file. Give the DLL the same name: the helpers in [PluginKit.h](#c-helpers-pluginkith) take the id from it. |
| `name` | As shown, such as `"SSH"`. |
| `description` | One sentence, shown in Settings. |
| `version` | The plugin's own version, as text. |

### Starting and stopping

```c
int  (*Load)(const TnHostApi* host, char* error, size_t errorSize);
int  (*CanUnload)(char* why, size_t whySize);
void (*Unload)(void);
```

- **`Load`** starts the plugin. Keep `host`. Return 1, or 0 with why, having stopped whatever you had started.
- **`CanUnload`** says whether it can stop now: 1, or 0 with why, such as a transfer that is running. Without it, it always can.
- **`Unload`** stops everything it started. See [Loading and unloading](#loading-and-unloading).

### Tabs, profiles and menus

```c
void (*Sections)(void* context, void (*add)(void* context, const TnSection* section));
void (*Profiles)(void* context, void (*add)(void* context, const TnProfile* profile));
void (*SectionMenu)(const char* section, void* context, void (*add)(void* context, const TnMenuItem* item));
void (*MenuItemChosen)(const char* itemId);
void (*Variants)(const char* profileId, void* context, void (*add)(void* context, const TnMenuItem* item));
int  (*VariantChosen)(const char* profileId, char* variant, size_t size);
```

- **`Sections`** gives its tabs, as [TnSection](#tnsection)s.
- **`Profiles`** gives what sessions can be started of, as [TnProfile](#tnprofile)s. One without an `id` or a `name` is left out.
- **`SectionMenu`** gives rows to put after the sessions and profiles in a tab's menu. It is asked for every tab, its own or another's, so check `section`.
- **`MenuItemChosen`** does what a row of `SectionMenu` stands for.
- **`Variants`** gives the choices for a profile with `TN_PROFILE_CHOOSE_VARIANT`, such as the serial ports there are. The `id` of the one chosen becomes the variant.
- **`VariantChosen`** is called after the choice and before the session starts. `variant` holds the id chosen; change it to what to start with, such as a folder you ask for here. Return 1 to start, or 0 to start nothing. Without it, the id is used as it is.

### Sessions of its own

```c
int (*OpenSession)(const char* profileId, const char* variant, int cols, int rows, const TnSessionIo* io,
                   TnSession* session, char* error, size_t errorSize);
```

- **`OpenSession`** starts a session of a profile with `TN_PROFILE_PLUGIN_SESSION`. Copy `*io`, fill in `*session`, and return 1; or return 0 with why, which is shown in the pane. `variant` is empty if the profile has none. To connect to something slow, return at once and connect on a thread, telling how it goes through `Output`.

Profiles without that flag run their `commandLine` in a pseudoconsole, and need no code.

### Commands and shortcuts

```c
void (*Commands)(void* context, void (*add)(void* context, const TnCommand* command));
void (*RunCommand)(const char* commandId);
void (*BarMarkClicked)(const char* markId);
```

- **`Commands`** gives commands for the command palette, as [TnCommand](#tncommand)s. In `keybindings` in settings.json, a command is `<plugin id>.<command id>`. **Settings > Shortcuts** lists only Termi-nous's own actions, not plugins' commands.
- **`RunCommand`** runs one, by its `id` without the plugin's.
- **`BarMarkClicked`** is called when a mark set with `SetBarMark` is clicked.

### Settings

```c
void (*ShowSettings)(void* owner);
void (*SettingsChanged)(void);
void (*GetSettingsTab)(void* context, void (*provide)(void* context, const TnSettingsTab* tab));
int  (*RunSettingsAction)(const char* actionId, void* owner);
```

- **`ShowSettings`** shows the plugin's settings in a window of its own, owned by `owner` (an `HWND`).
- **`SettingsChanged`** is called when settings.json has been read again, and when another plugin or the [host lookup list](remote.md#the-host-lookup-list) has changed this one's hosts. Read your settings again.
- **`GetSettingsTab`** (API 9) describes the plugin's page in the Settings dialog: call `provide` once with a [TnSettingsTab](#tnsettingstab-tnsettingsitem-and-tnsettingsaction). Without it, the page shows the version, and *Open Settings...* if there is a `ShowSettings`.
- **`RunSettingsAction`** (API 9) does what one of the page's buttons stands for. Return 1 to have the page asked for again. Ids beginning with `_` are Termi-nous' own.

### Working with other parts

```c
int  (*HandleAction)(const char* actionId, const char* payload, char* error, size_t errorSize);
int  (*SearchFiles)(const char* query, unsigned maxResults, void* context,
                    void (*add)(void* context, const char* path, int isFolder), char* provider, size_t providerSize);
void (*ListSecrets)(void* context, void (*add)(void* context, const char* ref, const char* label));
int  (*ReadSecret)(const char* ref, const char* purpose, void* owner, void* context,
                   void (*got)(void* context, const char* secret, size_t size), char* error, size_t errorSize);
void (*ListSaveTargets)(void* context, void (*add)(void* context, const char* targetId, const char* label));
int  (*SaveSecret)(const char* targetId, const char* title, const char* username, const char* secret, void* owner,
                   char* refOut, size_t refOutSize, char* error, size_t errorSize);
```

- **`HandleAction`** (API 5) does a named action another plugin, or Termi-nous, asks for with `InvokePluginAction`. Return 1 if it did, or 0 with why. The [SSH](plugins/ssh.md) plugin has one, `upload`, whose payload is paths, one a line. [FTP](plugins/ftp.md) has `connect`, whose payload is the name of a site to open. The [Network Scanner](plugins/scanner.md) has `scan`, whose payload is the address or name of one computer, and `available`, which does nothing and says that the plugin is on.
- **`SearchFiles`** (API 6) takes over the search in *Find Files* (`Ctrl+Shift+J`), as [Everything Search](plugins/everything.md) does. Call `add` with up to `maxResults` full paths, put the engine's name in `provider`, and return 1; or return 0 to leave the query to the next one, and in the end to Windows Search. A call with an empty `query` and a `maxResults` of 0 only asks whether it would answer, and as what. It is called on the window's thread as the user types, so it must be quick.
- **`ListSecrets`** (API 7) gives the passwords it can read, each with a reference and a label to show. References that aren't of a [known form](#saved-passwords) are left out.
- **`ReadSecret`** (API 7) reads one: 1 having called `got` with it, 0 with why, or -1 if `ref` isn't one of its own. It may ask the user something first, in a box owned by `owner`; `purpose` says what the password is for ("to connect to server1").
- **`ListSaveTargets`** (API 9) gives the places it can save a new password in, each with an id and a label.
- **`SaveSecret`** (API 9) saves one: 1 with its reference in `refOut`, 0 with why, or -1 if `targetId` isn't one of its own. [Password Managers](plugins/vault.md) is the plugin that does these four.

## What Termi-nous offers: TnHostApi

`Load` gets a `TnHostApi`. Every function takes its `host` field first, and may only be called on the window's thread. `apiVersion` is the version Termi-nous was built with.

```cpp
g_host->ShowBanner(g_host->host, "Done.", 4000);
```

### The window and messages

```c
void*          (*MainWindow)(void* host);
void*          (*ActiveMonitor)(void* host);
const char*    (*Theme)(void* host);
const wchar_t* (*ProgramPath)(void* host);
void           (*ShowBanner)(void* host, const char* text, int milliseconds);
void           (*ShowErrorBanner)(void* host, const char* text, int milliseconds, const char* helpFile, const char* section);
void           (*ShowHelp)(void* host, const char* helpFile, const char* section);
void           (*AddDialog)(void* host, void* hwnd);
void           (*RemoveDialog)(void* host, void* hwnd);
```

- **`MainWindow`** is the terminal's `HWND`, to own dialogs with.
- **`ActiveMonitor`** is the `HMONITOR` to open windows on.
- **`Theme`** is `"dark"`, `"light"` or `"highContrast"`.
- **`ProgramPath`** is the path of `Termi-nous.exe`, in UTF-16.
- **`ShowBanner`** shows a message over the terminal. 0 or less milliseconds means 4000.
- **`ShowErrorBanner`** (API 12) does so for something that went wrong, with a *Help* button that opens a help file at a section. There is no button if there is no such file.
- **`ShowHelp`** (API 12) opens a help file at a section. The files are `help\<name>.md` next to `Termi-nous.exe`. `helpFile` is that name, usually the plugin's id, or `"termi-nous"` for [Termi-nous' own](../HELP.MD); `section` is how one of its headings begins.
- **`AddDialog`** makes `Tab` and `Enter` work in a modeless dialog of the plugin's. Call **`RemoveDialog`** before destroying it.

### Settings

```c
size_t (*GetSetting)(void* host, const char* key, char* buffer, size_t size);
int    (*SetSetting)(void* host, const char* key, const char* json, char* error, size_t errorSize);
```

- **`GetSetting`** reads a top-level key of [settings.json](settings.md#settingsjson) as JSON text. It returns the size needed with the NUL, or 0 if the key isn't there. Call it with a null buffer for the size first.
- **`SetSetting`** saves one, leaving comments and everything else in the file as they were. It returns 0 with why if the text isn't JSON or the file can't be read or saved.

Keep a plugin's settings under one key named after it. Never put a password there: save a [reference](#saved-passwords).

### Hosts

```c
size_t (*GetHosts)(void* host, const char* pluginId, char* buffer, size_t size);
int    (*SaveHosts)(void* host, const char* pluginId, const char* json, char* error, size_t errorSize);
int    (*AddHost)(void* host, const char* pluginId, const char* json, char* name, size_t nameSize, char* error,
                  size_t errorSize);
```

From API 13. Termi-nous keeps a [host lookup list](remote.md#the-host-lookup-list) that plugins share, next to each one's own list. `pluginId` is one that has hosts: `ssh`, `telnet`, `rdp`, `vnc`, `ftp`, `rcon`, `webconsoles` or `cloud`. Hosts are JSON, in the form of that plugin's own list.

- **`GetHosts`** gives a plugin's hosts: its own, then the lookup list's. It returns sizes as `GetSetting` does, and 0 if there are none.
- **`SaveHosts`** saves what `GetHosts` gave, edited. Each host goes back to where it came from, and new ones to the plugin's own list. Other plugins whose hosts that changes get `SettingsChanged`.
- **`AddHost`** adds one host to the lookup list for a plugin, which gets `SettingsChanged`. It returns a [`TN_HOST_*`](#what-addhost-did), with what the host is called there in `name`, or 0 with why. The [Network Scanner](plugins/scanner.md) uses it.

### Tabs, marks and panels

```c
void (*ContributionsChanged)(void* host, const char* pluginId);
void (*SetBarMark)(void* host, const char* pluginId, const char* markId, const char* label, uint32_t color, int shown);
void (*SetSidePanel)(void* host, const char* pluginId, void* hwnd, int width);
int  (*EmbedWindow)(void* host, void* sessionContext, void* window);
```

- **`ContributionsChanged`** has Termi-nous ask for the sections, profiles, menus and commands again.
- **`SetBarMark`** shows a mark at the end of the tab bar, such as for a server that is running, changes it, or takes it away with `shown` 0. Clicking it calls `BarMarkClicked`.
- **`SetSidePanel`** keeps a child window of `MainWindow` along the right of the terminals, `width` device-independent pixels wide. A width of 0 takes it away. One is shown at a time: the latest, and when it goes, the one before it comes back.
- **`EmbedWindow`** shows another program's window in the pane of one of the plugin's own sessions, in place of its terminal, as [DOSBox](plugins/dosbox.md) does. `sessionContext` is the `context` of the `TnSessionIo` the session was opened with. Termi-nous fits the window to the pane, hides it with its tab, and can pop it out and back. A null `window` gives it back as it was. Returns 0 if there is no such session.

### Starting sessions

```c
void (*OpenProfile)(void* host, const char* pluginId, const char* profileId, const char* variant);
void (*OpenProfileElevated)(void* host, const char* pluginId, const char* profileId);
void (*OpenShellIn)(void* host, const char* folder);
```

- **`OpenProfile`** starts a session of a plugin's profile, with a variant if it has them.
- **`OpenProfileElevated`** starts one [as administrator](using.md#administrator-shells), if its `elevated` names a shell Termi-nous can run so. Termi-nous decides what runs, not the plugin.
- **`OpenShellIn`** starts a session of the default shell in a folder.

### The session in use

```c
int (*GetActiveSession)(void* host, void* context, void (*got)(void* context, const TnActiveSession* session));
int (*GetSessionText)(void* host, int what, void* context,
                      void (*got)(void* context, const char* text, size_t size, int which));
int (*TypeIntoActiveSession)(void* host, const char* text, int pressEnter);
int (*TypeSecretIntoActiveSession)(void* host, const char* secret, int pressEnter, char* why, size_t whySize);
```

- **`GetActiveSession`** calls `got` with a [TnActiveSession](#tnactivesession) and returns 1, or returns 0 if there is none.
- **`GetSessionText`** reads its text as UTF-8 with CRLF between lines. `what` is a [`TN_TEXT_*`](#which-text-to-read), and `which` says what was read. Returns 0 if there is no session or no such text. It still reads everything in privacy mode, which only hides things on the screen.
- **`TypeIntoActiveSession`** types text as a paste, then `Enter` if `pressEnter`, and brings the terminal forward. Returns 0 if there is no session.
- **`TypeSecretIntoActiveSession`** types a password as keystrokes. It goes to that session alone: not to the command history, not to other panes. Returns 0 with why if it can't, such as when typing goes to several panes.

### Any open session

```c
int (*GetSessionState)(void* host, uint64_t sessionId, void* context, void (*got)(void* context, const TnSessionState* state));
int (*GetSessionTextOf)(void* host, uint64_t sessionId, int what, void* context,
                        void (*got)(void* context, const char* text, size_t size, int which));
int (*TypeIntoSession)(void* host, uint64_t sessionId, const char* text, int pressEnter);
int (*SendKeyToSession)(void* host, uint64_t sessionId, uint32_t key, uint32_t mods, const char* text);
```

`sessionId` is the number in `TnActiveSession`, kept while the session is open. None of these brings the terminal forward or changes the session in use, and each returns 0 if the session has closed.

- **`GetSessionState`** (API 4) calls `got` with a [TnSessionState](#tnsessionstate).
- **`GetSessionTextOf`** (API 4) is `GetSessionText` for that session.
- **`TypeIntoSession`** (API 4) types text into it as a paste, then `Enter` if `pressEnter`. Any ESC in the text is left out.
- **`SendKeyToSession`** (API 11) presses a key there as the keyboard would, in whatever mode the program there asked for. `key` is a Windows virtual-key code (`VK_RETURN`, `VK_UP`, `'C'`), and `mods` holds [`TN_KEY_*`](#modifier-keys) flags. With `text`, it types that instead, as keystrokes rather than a paste, leaving out control characters. It also returns 0 if the session has ended or the key means nothing in a terminal.

### Other plugins and passwords

```c
int (*InvokePluginAction)(void* host, const char* pluginId, const char* actionId, const char* payload,
                          char* error, size_t errorSize);
int (*ReadSavedPassword)(void* host, const char* ref, const char* purpose, void* owner, void* context,
                         void (*got)(void* context, const char* secret, size_t size), char* error, size_t errorSize);
int (*ChooseSavedPassword)(void* host, void* owner, char* ref, size_t size);
```

- **`InvokePluginAction`** (API 5) asks another loaded plugin to do a named action: 1 if it did, or 0 with why.
- **`ReadSavedPassword`** (API 7) reads the password a [reference](#saved-passwords) names, and calls `got` with it. It may ask the user something first, in a box owned by `owner` (null for `MainWindow`). The buffer is wiped after `got` returns; wipe your copy too.
- **`ChooseSavedPassword`** (API 7) lets the user choose one: 1 with its reference in `ref`, which may hold the one chosen before, or 0 if cancelled. It also returns 0 if the reference doesn't fit in `size`; 2048 bytes is plenty.

## Structures

### TnSection

A tab of the tab bar, holding one kind of session.

| Field | Meaning |
|---|---|
| `name` | Shown, and what profiles name it by. |
| `color` | `0xRRGGBB`. |
| `emptyHint` | Shown in its menu when nothing can be started from it. |

### TnProfile

Something the user can start a session of.

| Field | Meaning |
|---|---|
| `id` | Unique within the plugin. Keep it the same from one start to the next: restored sessions name it. |
| `name` | Shown, such as `"SSH: Web"`. |
| `section` | The name of the tab it belongs to. |
| `kind` | `"ssh"`, `"telnet"`, `"serial"`, `"local"` and so on: the colour of its sessions' header. Null means `"local"`. |
| `icon` | Short text or an emoji. |
| `color` | `0xRRGGBB`. |
| `commandLine` | Run in a pseudoconsole, unless `TN_PROFILE_PLUGIN_SESSION` is set. |
| `sessionName` | What its sessions are called, numbered when alike. Null for the title the shell sets. |
| `flags` | [`TN_PROFILE_*`](#profile-flags), added together. |
| `elevated` | [`TN_ELEVATED_*`](#administrator-shells): also offered as administrator. |
| `startingDirectory` | The folder it starts in, or null for the usual one. |
| `timezone` | API 8: the [timezone](remote.md#production-warnings-and-remote-timezones) whose time its sessions show, such as `"Europe/London"` or `"UTC+9"`, or null. |
| `iconFile` | API 10: an image file (PNG, ICO or JPEG) shown as its icon in its tab's menu, or null. Read again when the file changes. |

### TnMenuItem

A row in a tab's menu, or a variant to choose.

| Field | Meaning |
|---|---|
| `id` | Passed back when it is chosen. |
| `label` | Shown. |
| `badge` | Short text at the right, or null. |

### TnCommand

| Field | Meaning |
|---|---|
| `id` | Passed to `RunCommand`. |
| `label` | Shown in the command palette. |
| `shortcut` | Such as `"ctrl+shift+l"`, or null. The user can change it. See the [shortcuts already taken](keyboard-shortcuts.md). |

### TnSessionIo

How a plugin's own session reports to Termi-nous. Any thread may call these, until `Close` returns.

| Field | Meaning |
|---|---|
| `context` | Pass it to both functions. It also names the session for `EmbedWindow`. |
| `Output(context, data, size)` | Text for the terminal: UTF-8, with escape sequences, and CRLF to start a line. |
| `Exited(context, code)` | Call once, when the session has ended by itself. `Close` still comes later. |

### TnSession

A session the plugin runs, filled in by `OpenSession`. Termi-nous calls these on the window's thread.

| Field | Meaning |
|---|---|
| `self` | Yours: passed to the three functions. |
| `Write(self, data, size)` | What is typed, as a terminal sends it. `Enter` is a CR. |
| `Resize(self, cols, rows)` | The pane has a new size. |
| `Close(self)` | End the session and free it. Once this returns, `TnSessionIo` may not be called any more, so stop its threads first. |

### TnActiveSession

| Field | Meaning |
|---|---|
| `pluginId`, `profileId` | The plugin its profile came from, and the profile's id there, or `""`. |
| `profileName`, `kind`, `commandLine` | As in its profile. |
| `workingDirectory` | As the shell last said (OSC 7), or `""`. |
| `title` | As the shell last set it. |
| `sessionContext` | For the plugin's own sessions: the `TnSessionIo` context it was opened with. |
| `sessionId` | API 4: the session's number, kept while it is open. |
| `production` | API 8: 1 if it is marked as a [production system](remote.md#production-warnings-and-remote-timezones). Ask before doing anything there that changes something. |
| `timezone` | API 8: its timezone, or `""`. |

### TnSessionState

What `GetSessionState` gives (API 4). Most of it needs [shell integration](using.md#shell-integration-and-folding-output).

| Field | Meaning |
|---|---|
| `sessionId`, `profileName`, `kind`, `workingDirectory`, `title` | As in `TnActiveSession`. |
| `alive` | 0 once what runs in it has ended. |
| `shellIntegration` | 1 once the shell has marked a prompt. |
| `prompts` | How many prompts it has marked so far. One more means a command has finished. |
| `lastExitCode` | The exit code of the command that finished before the latest prompt, or -1. |
| `broadcast` | 1 while typing in its tab goes to all of its panes. |
| `atPrompt` | 1 at an empty prompt; 0 if not (a command is running, or something is typed); -1 if it can't tell. |

### TnSettingsTab, TnSettingsItem and TnSettingsAction

A plugin's page in the Settings dialog (API 9). A `TnSettingsTab` has:

| Field | Meaning |
|---|---|
| `title` | Its name in the list on the left. Null for the plugin's `name`. |
| `subtitle` | A sentence above the list. Null for the plugin's `description`. |
| `details` | Notes below the list, of several lines if need be, or null. |
| `items`, `itemCount` | The rows, as `TnSettingsItem`s: a `label` for the left column and a `value` for the right one. |
| `actions`, `actionCount` | The buttons, as `TnSettingsAction`s: an `id` for `RunSettingsAction` and a `label`. |

## Constants

`TN_PLUGIN_API_VERSION` is 13. `TN_PLUGIN_EXPORT` exports `TnGetPlugin` from the DLL.

### Profile flags

| Constant | Value | Meaning |
|---|---|---|
| `TN_PROFILE_PLUGIN_SESSION` | 0x1 | The plugin runs the session (`OpenSession`), rather than a command line. |
| `TN_PROFILE_CHOOSE_VARIANT` | 0x2 | Starting one first offers the plugin's `Variants`. |
| `TN_PROFILE_VARIANT_IS_FOLDER` | 0x4 | The variant chosen is the folder to start in. |
| `TN_PROFILE_PRODUCTION` | 0x8 | A production system: its sessions show a warning all the time. |

### Administrator shells

| Constant | Value | Meaning |
|---|---|---|
| `TN_ELEVATED_NONE` | 0 | Not offered as administrator. |
| `TN_ELEVATED_GIT_BASH` | 4 | Git Bash, from Program Files. |

### Which text to read

| Constant | Value | Meaning |
|---|---|---|
| `TN_TEXT_AUTO` | 0 | The selection; else the last command's output; else the screen. |
| `TN_TEXT_SELECTION` | 1 | What is selected. |
| `TN_TEXT_LAST_OUTPUT` | 2 | The last command's output, where the shell marks its commands. |
| `TN_TEXT_SCREEN` | 3 | What is on the screen. |
| `TN_TEXT_ALL` | 4 | The scrollback and the screen. |
| `TN_TEXT_LAST_COMMAND` | 5 | The last command as typed, and its output. |

### Modifier keys

`TN_KEY_SHIFT` is 1, `TN_KEY_CTRL` is 2 and `TN_KEY_ALT` is 4. Add them together.

### What AddHost did

| Constant | Value | Meaning |
|---|---|---|
| `TN_HOST_ADDED` | 1 | Added. |
| `TN_HOST_ALREADY` | 2 | The plugin has that address and port already: nothing was changed. |
| `TN_HOST_PLUGIN_OFF` | 3 | Added, and there for the plugin once it is turned on. |

## How to do common things

| To | Use | See it in |
|---|---|---|
| Start a program in a tab | A profile with a `commandLine` | [Git Bash](plugins/gitbash.md), [Python](plugins/python.md) |
| Run a session yourself | `TN_PROFILE_PLUGIN_SESSION` and `OpenSession` | [Telnet](plugins/telnet.md), [RCON](plugins/rcon.md) |
| Ask something before a session starts | `TN_PROFILE_CHOOSE_VARIANT`, `Variants` and `VariantChosen` | [Serial](plugins/serial.md), [AI Agents](plugins/agents.md) |
| Show another window in a pane | `EmbedWindow` | [DOSBox](plugins/dosbox.md), [Remote Desktop](plugins/rdp.md), [VNC](plugins/vnc.md), [Web Consoles](plugins/webconsoles.md) |
| Show a panel beside the terminal | `SetSidePanel` | [Output Inspector](plugins/inspector.md), [AI Assistant](plugins/assistant.md) |
| Read what a session shows | `GetSessionText` | [Output Inspector](plugins/inspector.md) |
| Run something in the background | A thread, a message-only window and `SetBarMark` | [TFTP Server](plugins/tftp.md) |
| List things found on the PC | A thread, then `ContributionsChanged` | [Containers](plugins/containers.md), [Cloud & VMs](plugins/cloud.md) |
| Open a window of its own | `ActiveMonitor`, `AddDialog` and `RemoveDialog` | [FTP](plugins/ftp.md), [Network Scanner](plugins/scanner.md) |

### Saved passwords

A saved password is named by a reference, which is safe to keep in settings.json. Plugins keep it as a host's `passwordFrom`.

| Reference | Where the password is |
|---|---|
| `vault:<name>` | Termi-nous' [Secret Vault](passwords-and-logs.md#secret-vault) |
| `cred:<target>` | Windows Credential Manager |
| `op:`, `bw:`, `dashlane:`, `keeper:`, `keepass:` | A password manager's entry, read by [Password Managers](plugins/vault.md) |

Let the user pick with `ChooseSavedPassword`, save the reference, and read the password with `ReadSavedPassword` only when it is needed. Wipe your copy afterwards.

### Waiting for a command to finish

Read `prompts` with `GetSessionState` before typing the command with `TypeIntoSession`, then ask again on a timer. When `prompts` is higher, the command has finished: `lastExitCode` says how it went, and `GetSessionTextOf` with `TN_TEXT_LAST_OUTPUT` reads what it printed. This needs shell integration, so check `shellIntegration` first.

### Help for a plugin

Put a Markdown file named `<id>.md` in the `help` folder next to `Termi-nous.exe`. The *Help* button of `ShowErrorBanner` opens it at the section named. In Termi-nous' own source it is `plugins/<id>/HELP.MD`, which the build copies there.

## C++ helpers: PluginKit.h

[plugins/PluginKit.h](../plugins/PluginKit.h) is for plugins built within Termi-nous' source, as it uses files from `src`. Everything is in the namespace `tn::plugin`.

| Helper | What it does |
|---|---|
| `Host()` | The `TnHostApi`. Set it in `Load`, and to null in `Unload`. |
| `Module()`, `Id()` | The plugin's DLL, and its id (the DLL's name). |
| `MainWindow()`, `ActiveMonitor()` | As in `TnHostApi`, as an `HWND` and an `HMONITOR`. |
| `Banner(text, ms)` | `ShowBanner`. |
| `HelpBanner(text, ms, help)` | `ShowErrorBanner`, for what is in the error log already or doesn't belong there. |
| `ErrorBanner(text, ms, help)` | The same, and writes it to the [error log](passwords-and-logs.md#error-log). |
| `Warn(warnings)` | Shows the first of several things wrong with the settings, and logs them all. |
| `Setting(key)`, `SaveSetting(key, value)` | A top-level key of settings.json as a `Json`. |
| `Hosts()`, `SaveHosts(hosts)` | The plugin's hosts, with the lookup list's. |
| `ReadSavedPassword(...)`, `ChooseSavedPassword(...)` | As in `TnHostApi`, with `std::string`. |
| `CopyOut(text, buffer, size)` | Fills an `error` or `why` buffer safely. |
| `RunAndRead(...)` | Runs a program without a window and collects what it prints, with a time limit. For your own threads. |
| `MakeKillJob()`, `EndJobAndJoin(job, thread)` | Ends the programs a thread has started, and the thread, when the plugin unloads. |
| `PickFolder(owner, title, out)` | Windows' folder picker. |
| `OpenWindowsSettings(target, name)` | Opens a page of Windows' settings, or a tool such as `devmgmt.msc`. |
| `Mailbox` | A message-only window: `Post` from any thread, and its handler runs on the window's thread. |
| `ProvideSettingsTab(...)` | Fills in a `TnSettingsTab` from C++ strings and lists. |

To add a plugin to Termi-nous' own build, put it in `plugins/<id>` with a `HELP.MD`, and add a line to [CMakeLists.txt](../CMakeLists.txt) next to the others:

```cmake
terminous_plugin(plugin_hello hello plugins/hello/HelloPlugin.cpp)
```

See [Building and development](development.md) for the rest of the build.

## Testing a plugin

`plugin_contract_tests`, built with Termi-nous, checks the rules above for every plugin in a folder:

```bat
out\build\windows-x64-release\plugin_contract_tests.exe C:\path\to\folder
```

It loads and unloads each plugin six times, calls every function with null, empty, very long and invalid strings and with tiny buffers, and looks for crashes, writes past a buffer, leaks, and threads or windows left behind. See [Memory-safety tests](development.md#memory-safety-tests).

Two more things help:

- **`errors.log`** has the reasons plugins didn't load, and exceptions they let out: *Open Error Log* in the command palette.
- **Turning it off and on** in **Settings > Plugins** a few times shows quickly whether `Unload` leaves anything behind. To replace the DLL, turn the plugin off first: Windows won't overwrite one that is loaded.

## Version history

A plugin only loads in a Termi-nous with the same API version, so this is what changed for a plugin being brought up to date. New fields and functions are added at the end of their structures.

| API | Added |
|---|---|
| 4 | `sessionId`, `GetSessionState`, `TypeIntoSession`, `GetSessionTextOf` |
| 5 | `InvokePluginAction`, `HandleAction` |
| 6 | `SearchFiles` |
| 7 | `ReadSavedPassword`, `ChooseSavedPassword`, `ListSecrets`, `ReadSecret` |
| 8 | `production` and `timezone` for sessions, `timezone` and `TN_PROFILE_PRODUCTION` for profiles |
| 9 | `GetSettingsTab`, `RunSettingsAction`, `ListSaveTargets`, `SaveSecret` |
| 10 | `iconFile` |
| 11 | `SendKeyToSession`, `TN_KEY_*` |
| 12 | `ShowErrorBanner`, `ShowHelp` |
| 13 | `GetHosts`, `SaveHosts`, `AddHost`, `TN_HOST_*` |
