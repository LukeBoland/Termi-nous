/* The Termi-nous plugin API. docs/plugin-api.md explains it, with an example.
 *
 * A plugin is a DLL in the "plugins" folder next to Termi-nous.exe that exports
 *
 *     const TnPlugin* TnGetPlugin(void);
 *
 * Termi-nous loads every plugin it finds there (unless the user has turned it off), and can load and unload them while
 * it runs. A plugin adds things to Termi-nous by answering its questions (what sections, profiles, menu items and
 * commands it has) and does things through the TnHostApi it is given when it loads.
 *
 * The rules:
 *   - Strings are UTF-8 and end in a NUL. A pointer passed in a call is only good until that call returns.
 *   - Lists are handed over one item at a time through an `add` callback, so neither side frees the other's memory.
 *   - Termi-nous calls a plugin only on its window thread, and a plugin may call TnHostApi only on that thread,
 *     except for TnSessionIo, which is for any thread.
 *   - Unload must leave nothing of the plugin running: no threads, windows, timers or callbacks. After it returns, the
 *     DLL is unloaded.
 *   - Everything optional may be NULL.
 *   - A function given a NULL string or callback it needs does nothing (and returns 0, or -1 from ReadSecret), and
 *     one given a buffer writes no more than its size, ending what it writes with a NUL; tests/plugin_contract_tests
 *     checks every plugin for both.
 */
#ifndef TERMINOUS_PLUGIN_H
#define TERMINOUS_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TN_PLUGIN_API_VERSION 13

#ifdef _WIN32
#define TN_PLUGIN_EXPORT __declspec(dllexport)
#else
#define TN_PLUGIN_EXPORT
#endif

/* A tab of the tab bar, holding one kind of session. */
typedef struct TnSection {
    const char* name;       /* shown, and the key; profiles name it */
    uint32_t color;         /* 0xRRGGBB */
    const char* emptyHint;  /* shown in its menu when nothing can be started from it */
} TnSection;

/* Profile flags. */
#define TN_PROFILE_PLUGIN_SESSION 0x1  /* the plugin runs the session (OpenSession), rather than a command line */
#define TN_PROFILE_CHOOSE_VARIANT 0x2  /* starting one first offers the plugin's Variants, such as serial ports */
#define TN_PROFILE_VARIANT_IS_FOLDER 0x4  /* the variant chosen is the folder to start in */
#define TN_PROFILE_PRODUCTION 0x8  /* production system: show a constantly visible warning on the session */

/* Shells Termi-nous itself can run as administrator, for TnProfile.elevated. */
#define TN_ELEVATED_NONE 0
#define TN_ELEVATED_GIT_BASH 4

/* Something the user can start a session of. */
typedef struct TnProfile {
    const char* id;           /* unique within the plugin, and kept: restored sessions name it */
    const char* name;         /* shown, such as "SSH: Web" */
    const char* section;      /* the TnSection it belongs to */
    const char* kind;         /* "ssh", "telnet", "serial", "local"...: the colour of its sessions' header */
    const char* icon;         /* short text or an emoji */
    uint32_t color;           /* 0xRRGGBB */
    const char* commandLine;  /* run in a pseudoconsole, unless TN_PROFILE_PLUGIN_SESSION */
    const char* sessionName;  /* what its sessions are called, numbered when alike; NULL for the shell's own title */
    uint32_t flags;
    int elevated;             /* TN_ELEVATED_*: also offered as administrator */
    const char* startingDirectory;  /* the folder it starts in, or NULL for the usual one */
    const char* timezone;     /* API 8: IANA/UTC timezone override for this session, or NULL for default */
    const char* iconFile;     /* API 10: an image file (PNG, ICO, JPEG) shown as its icon in its section's menu, beside
                                 it and its open sessions, or NULL. Read again when the file changes. */
} TnProfile;

/* A row in a section's menu, or a variant to choose. */
typedef struct TnMenuItem {
    const char* id;     /* passed back when chosen */
    const char* label;
    const char* badge;  /* short text at the right, or NULL */
} TnMenuItem;

/* A command for the command palette, and perhaps a shortcut. */
typedef struct TnCommand {
    const char* id;
    const char* label;
    const char* shortcut;  /* such as "ctrl+shift+l", or NULL; the user's keybindings can change it */
} TnCommand;

/* How a plugin's own session reports, from any thread. */
typedef struct TnSessionIo {
    void* context;
    void (*Output)(void* context, const char* data, size_t size);  /* text for the terminal */
    void (*Exited)(void* context, int code);                         /* once, when it has ended by itself */
} TnSessionIo;

/* A session the plugin runs: filled in by OpenSession. */
typedef struct TnSession {
    void* self;
    void (*Write)(void* self, const char* data, size_t size);  /* what is typed */
    void (*Resize)(void* self, int cols, int rows);
    void (*Close)(void* self);  /* ends and frees it; it calls TnSessionIo no more once this returns */
} TnSession;

/* The session the user is in, for GetActiveSession. */
typedef struct TnActiveSession {
    const char* pluginId;          /* the plugin its profile came from, or "" */
    const char* profileId;         /* its id in that plugin, or "" */
    const char* profileName;
    const char* kind;
    const char* commandLine;
    const char* workingDirectory;  /* as the shell last said (OSC 7), or "" */
    const char* title;             /* as the shell last set it */
    void* sessionContext;          /* for the plugin's own sessions: the TnSessionIo context it was opened with */
    uint64_t sessionId;            /* the session's own number, kept while it is open (API 4) */
    int production;                /* 1 if the session is marked as a production system (API 8) */
    const char* timezone;          /* effective timezone for the session, or "" (API 8) */
} TnActiveSession;

/* A session's state, for GetSessionState (API 4). */
typedef struct TnSessionState {
    uint64_t sessionId;
    const char* profileName;
    const char* kind;
    const char* workingDirectory;  /* as the shell last said (OSC 7), or "" */
    const char* title;
    int alive;                     /* 0 once what runs in it has ended */
    int shellIntegration;          /* 1 once the shell has marked a prompt (OSC 133 A) */
    uint32_t prompts;              /* how many prompts it has marked so far: one more means a command has finished */
    int lastExitCode;              /* the exit code of the command that finished before the latest prompt, or -1 */
    int broadcast;                 /* 1 while typing in its tab goes to all of its panes */
    int atPrompt;                  /* 1: at an empty prompt; 0: not (a command running, or something typed); -1: can't
                                    * tell (the shell doesn't mark where its command starts, OSC 133 B) */
} TnSessionState;

/* Which text GetSessionText reads, and which it read. */
#define TN_TEXT_AUTO 0         /* the selection; else the last command's output; else the screen */
#define TN_TEXT_SELECTION 1    /* what is selected */
#define TN_TEXT_LAST_OUTPUT 2  /* the output of the last command, where the shell marks commands (OSC 133) */
#define TN_TEXT_SCREEN 3       /* what is on the screen */
#define TN_TEXT_ALL 4          /* the scrollback and the screen */
#define TN_TEXT_LAST_COMMAND 5 /* the last command as typed at its prompt, and its output (OSC 133); hosts before it
                                  treat it as TN_TEXT_AUTO */

/* What Termi-nous offers plugins. Every function takes `host` first. */
typedef struct TnHostApi {
    uint32_t apiVersion;
    void* host;

    void* (*MainWindow)(void* host);     /* the terminal's HWND, to own dialogs */
    void* (*ActiveMonitor)(void* host);  /* HMONITOR to open windows on */
    const char* (*Theme)(void* host);    /* "dark", "light" or "highContrast" */
    const wchar_t* (*ProgramPath)(void* host);  /* Termi-nous.exe, such as for SSH_ASKPASS */
    void (*ShowBanner)(void* host, const char* text, int milliseconds);

    /* Top-level keys of settings.json, as JSON text. GetSetting returns the size needed with the NUL, or 0 if the key
     * isn't there. SetSetting keeps comments and everything else; it returns 0 with a reason if it can't. */
    size_t (*GetSetting)(void* host, const char* key, char* buffer, size_t size);
    int (*SetSetting)(void* host, const char* key, const char* json, char* error, size_t errorSize);

    /* Ask again for this plugin's sections, profiles, menus and commands. */
    void (*ContributionsChanged)(void* host, const char* pluginId);
    /* A mark at the end of the tab bar, such as a server that is running; clicking it calls BarMarkClicked. */
    void (*SetBarMark)(void* host, const char* pluginId, const char* markId, const char* label, uint32_t color, int shown);
    /* A modeless dialog of the plugin's, so that Tab and Enter work in it. */
    void (*AddDialog)(void* host, void* hwnd);
    void (*RemoveDialog)(void* host, void* hwnd);
    /* The session the user is in: calls `got` and returns 1, or returns 0 if there is none. */
    int (*GetActiveSession)(void* host, void* context, void (*got)(void* context, const TnActiveSession* session));
    /* A child window of MainWindow, kept along the right of the terminals, `width` device-independent pixels wide;
     * 0 takes it away. One is shown at a time: the latest, and when it goes, the one before it comes back. */
    void (*SetSidePanel)(void* host, const char* pluginId, void* hwnd, int width);
    /* Starts a session of one of the plugin's profiles, with a variant if it has them. */
    void (*OpenProfile)(void* host, const char* pluginId, const char* profileId, const char* variant);
    /* Starts one of the plugin's profiles as administrator, if its `elevated` names a shell Termi-nous can run so.
     * What runs is fixed by Termi-nous, from where Windows or the shell's installer put it, not by the plugin. */
    void (*OpenProfileElevated)(void* host, const char* pluginId, const char* profileId);
    /* Types `text` into the session in use, as a paste (bracketed, if the program there asked for that), then Enter if
     * `pressEnter`, and brings the terminal forward. Returns 0 if there is no session. */
    int (*TypeIntoActiveSession)(void* host, const char* text, int pressEnter);
    /* Starts a session of the default shell in `folder`. */
    void (*OpenShellIn)(void* host, const char* folder);
    /* Types a password or other secret into the session in use, as keystrokes, then Enter if `pressEnter`. It is
     * written to the session alone: not to the command history, not to other panes, and not on screen by Termi-nous.
     * Returns 0 with why if it can't, such as when there is no session or input goes to several panes. */
    int (*TypeSecretIntoActiveSession)(void* host, const char* secret, int pressEnter, char* why, size_t whySize);
    /* Shows another program's window (an HWND, such as an emulator's) in the pane of one of the plugin's sessions,
     * in place of its terminal: `sessionContext` is the TnSessionIo context the session was opened with. Termi-nous
     * keeps it fitted to the pane, hides it with its tab, and can pop it out to a window of its own and back. NULL
     * gives it back as it was. Returns 0 if there is no such session. */
    int (*EmbedWindow)(void* host, void* sessionContext, void* window);
    /* Text of the session in use, as UTF-8 with CRLF between lines: `what` is a TN_TEXT_*. Calls `got` with the text
     * and which of them it is, and returns 1; returns 0 if there is no session or no such text (nothing selected, or no
     * command output marked). In privacy mode it still reads what the session holds: only the screen hides it. */
    int (*GetSessionText)(void* host, int what, void* context,
                          void (*got)(void* context, const char* text, size_t size, int which));

    /* API 4: any open session, by its TnActiveSession.sessionId, whether or not it is the one in use. */
    /* Calls `got` with the session's state and returns 1, or returns 0 if there is no such session (it has closed). */
    int (*GetSessionState)(void* host, uint64_t sessionId, void* context, void (*got)(void* context, const TnSessionState* state));
    /* Types `text` into that session alone, as a paste (bracketed, if the program there asked for that; any ESC in it
     * left out), then Enter if `pressEnter`. It doesn't bring the terminal forward or change the session in use.
     * Returns 0 if there is none. */
    int (*TypeIntoSession)(void* host, uint64_t sessionId, const char* text, int pressEnter);
    /* GetSessionText for that session. TN_TEXT_SELECTION reads its selection, if it has one. */
    int (*GetSessionTextOf)(void* host, uint64_t sessionId, int what, void* context,
                            void (*got)(void* context, const char* text, size_t size, int which));

    /* API 5: asks another loaded plugin to perform a named action with a UTF-8 payload (such as "ssh" / "upload").
     * Returns 1 if handled, or 0 with why. */
    int (*InvokePluginAction)(void* host, const char* pluginId, const char* actionId, const char* payload,
                              char* error, size_t errorSize);

    /* API 7: the password a host's saved password ("passwordFrom") names: "vault:<name>" (the Secret Vault),
     * "cred:<target>" (Windows Credential Manager), or a password manager's entry ("op:", "bw:", "dashlane:", "keeper:",
     * "keepass:"), read by the plugin that has it. Calls `got` with it (the buffer is wiped afterwards) and returns 1,
     * or returns 0 with why. It may ask the user something first, such as a master password, in a box owned by `owner`
     * (an HWND, or NULL for MainWindow); `purpose` says what the password is for ("to connect to server1"). */
    int (*ReadSavedPassword)(void* host, const char* ref, const char* purpose, void* owner, void* context,
                             void (*got)(void* context, const char* secret, size_t size), char* error, size_t errorSize);
    /* Lets the user choose a saved password, in a box owned by `owner`: the Secret Vault's and Credential Manager's at
     * once, and the password managers' entries when asked for. 1 with its reference in `ref` (which may hold the one
     * chosen before), or 0 if cancelled. */
    int (*ChooseSavedPassword)(void* host, void* owner, char* ref, size_t size);

    /* API 11: presses a key in that session alone, as the keyboard would, in whatever mode the program there asked
     * for (application cursor keys, the Kitty keyboard protocol). `key` is a Windows virtual-key code (VK_RETURN,
     * VK_UP, 'C' for Ctrl+C...) and `mods` TN_KEY_* flags. With `text` (UTF-8, not empty), types it instead, as
     * keystrokes rather than a paste; control characters and ESC in it are left out. It doesn't bring the terminal
     * forward or change the session in use. Returns 0 if there is no such session, it has ended, or the key has no
     * meaning in a terminal. */
    int (*SendKeyToSession)(void* host, uint64_t sessionId, uint32_t key, uint32_t mods, const char* text);

    /* API 12: help. The help files are help\<name>.md next to Termi-nous.exe: `helpFile` is that name, usually the
     * plugin's id, or "termi-nous" for Termi-nous' own; `section` is how one of its headings begins. */
    /* ShowBanner for something that went wrong: with a Help button that opens the file there, if there is such a file. */
    void (*ShowErrorBanner)(void* host, const char* text, int milliseconds, const char* helpFile, const char* section);
    void (*ShowHelp)(void* host, const char* helpFile, const char* section);

    /* API 13: hosts. Termi-nous keeps a lookup list of machines that its plugins share, "hostLookup" in settings.json,
     * next to each plugin's own list there. `pluginId` is one that has hosts: "ssh", "telnet", "rdp", "vnc", "ftp",
     * "rcon", "webconsoles" or "cloud"; hosts are JSON, in the form of that plugin's own list. */
    /* The plugin's hosts: its own list, then the lookup list's. As GetSetting: the size needed with the NUL, or 0 if
     * there are none. */
    size_t (*GetHosts)(void* host, const char* pluginId, char* buffer, size_t size);
    /* Saves what GetHosts gave, edited: each host goes back to where it came from, and new ones to the plugin's own
     * list. Other plugins whose hosts that changes get SettingsChanged. Returns 0 with why if it can't. */
    int (*SaveHosts)(void* host, const char* pluginId, const char* json, char* error, size_t errorSize);
    /* Adds one host to the lookup list for a plugin, which gets SettingsChanged. Returns a TN_HOST_*, with what the host
     * is called there in `name`, or 0 with why. */
    int (*AddHost)(void* host, const char* pluginId, const char* json, char* name, size_t nameSize, char* error,
                   size_t errorSize);
} TnHostApi;

/* What AddHost did (API 13). */
#define TN_HOST_ADDED 1
#define TN_HOST_ALREADY 2     /* the plugin has that address and port: nothing was changed */
#define TN_HOST_PLUGIN_OFF 3  /* added, and there for the plugin once it is turned on */

/* Modifiers for SendKeyToSession (API 11). */
#define TN_KEY_SHIFT 1
#define TN_KEY_CTRL 2
#define TN_KEY_ALT 4

/* API 9: a plugin's settings tab displayed inside the main Termi-nous Settings dialog. */
typedef struct TnSettingsItem {
    const char* label;   /* left column, e.g. "Saved hosts", "Host: prod-web", "Status" */
    const char* value;   /* right column, e.g. "ops@web.example.com:22 | PROD | America/New_York" */
} TnSettingsItem;

typedef struct TnSettingsAction {
    const char* id;      /* passed back to RunSettingsAction */
    const char* label;   /* button caption, e.g. "Manage Hosts..." */
} TnSettingsAction;

typedef struct TnSettingsTab {
    const char* title;               /* vertical tab caption, e.g. "SSH", "Web Consoles", "RCON" */
    const char* subtitle;            /* heading / summary sentence shown above the settings list */
    const char* details;             /* optional multi-line notes or hints shown below the list (or NULL) */
    const TnSettingsItem* items;     /* live settings / status rows (or NULL) */
    size_t itemCount;
    const TnSettingsAction* actions; /* interactive action buttons (or NULL) */
    size_t actionCount;
} TnSettingsTab;

/* A plugin: what TnGetPlugin returns. It must stay valid while the DLL is loaded. */
typedef struct TnPlugin {
    uint32_t apiVersion;      /* TN_PLUGIN_API_VERSION */
    const char* id;           /* such as "ssh": short, lower case, unique */
    const char* name;         /* such as "SSH" */
    const char* description;  /* a sentence */
    const char* version;

    /* Starts it: 1, or 0 with why. */
    int (*Load)(const TnHostApi* host, char* error, size_t errorSize);
    /* Whether it can stop now: 1, or 0 with why (such as a transfer running). */
    int (*CanUnload)(char* why, size_t whySize);
    /* Stops everything it started. */
    void (*Unload)(void);

    void (*Sections)(void* context, void (*add)(void* context, const TnSection* section));
    void (*Profiles)(void* context, void (*add)(void* context, const TnProfile* profile));
    /* Rows after the sessions and profiles in a section's menu (its own or another's), and what choosing one does. */
    void (*SectionMenu)(const char* section, void* context, void (*add)(void* context, const TnMenuItem* item));
    void (*MenuItemChosen)(const char* itemId);
    /* The choices for a TN_PROFILE_CHOOSE_VARIANT profile; the id of the one chosen becomes the variant. */
    void (*Variants)(const char* profileId, void* context, void (*add)(void* context, const TnMenuItem* item));
    /* Starts a TN_PROFILE_PLUGIN_SESSION session: 1 with `session` filled in, or 0 with why. */
    int (*OpenSession)(const char* profileId, const char* variant, int cols, int rows, const TnSessionIo* io,
                       TnSession* session, char* error, size_t errorSize);

    void (*Commands)(void* context, void (*add)(void* context, const TnCommand* command));
    void (*RunCommand)(const char* commandId);
    /* Its settings, in a window of its own, owned by `owner`. NULL if it has none. */
    void (*ShowSettings)(void* owner);
    void (*BarMarkClicked)(const char* markId);
    /* settings.json has been read again. */
    void (*SettingsChanged)(void);
    /* One of Variants was chosen, before the session starts. Returns 0 to start nothing, or 1 with `variant` (which
     * holds the id chosen) set to what to start with, such as a folder the plugin asked for. NULL to take the id. */
    int (*VariantChosen)(const char* profileId, char* variant, size_t size);
    /* API 5: handles a named action invoked by the host or another plugin. Returns 1 if handled, or 0 with error. */
    int (*HandleAction)(const char* actionId, const char* payload, char* error, size_t errorSize);
    /* API 6: a file search that takes over from the one built in (Windows Search and the active folder), such as
     * Everything's. Called on the window's thread for each query typed into Find Files (Ctrl+Shift+J): calls `add` for
     * up to `maxResults` matches (full paths, UTF-8) and returns 1, or returns 0 to leave the query to the built-in
     * search (when its engine isn't running, for example). `provider` gets its name as shown ("Everything"). NULL for
     * none. */
    int (*SearchFiles)(const char* query, unsigned maxResults, void* context,
                       void (*add)(void* context, const char* path, int isFolder), char* provider, size_t providerSize);
    /* API 7: secrets the plugin can read for a host's saved password, such as a password manager's entries. ListSecrets
     * calls `add` with each one's reference (as ReadSecret takes it, such as "bw:<id>") and a label to show; it may
     * take some seconds. ReadSecret returns -1 if `ref` isn't one of its own, 1 having called `got` with the secret,
     * or 0 with why; it may ask the user first, in a box owned by `owner`, for `purpose` (see ReadSavedPassword). NULL
     * for none. */
    void (*ListSecrets)(void* context, void (*add)(void* context, const char* ref, const char* label));
    int (*ReadSecret)(const char* ref, const char* purpose, void* owner, void* context,
                      void (*got)(void* context, const char* secret, size_t size), char* error, size_t errorSize);
    /* API 9: unified settings tab inside the main Termi-nous Settings dialog. GetSettingsTab calls `provide` with
     * the plugin's tab description (title, live settings rows, notes, and action buttons). RunSettingsAction handles
     * an action button clicked inside that tab (owned by `owner` HWND) and returns 1 if the tab should refresh. */
    void (*GetSettingsTab)(void* context, void (*provide)(void* context, const TnSettingsTab* tab));
    int (*RunSettingsAction)(const char* actionId, void* owner);
    /* API 9: saving a new credential into an available password manager (1Password, Bitwarden, KeePassXC, Keeper).
     * ListSaveTargets calls `add` with (targetId, displayLabel). SaveSecret saves (title, username, secret) into
     * `targetId` (asking to unlock if needed, owned by `owner`), writes the resulting ref (e.g. "op:<id>") into
     * `refOut`, and returns 1; returns 0 with why in `error`, or -1 if `targetId` isn't one of this plugin's targets. */
    void (*ListSaveTargets)(void* context, void (*add)(void* context, const char* targetId, const char* label));
    int (*SaveSecret)(const char* targetId, const char* title, const char* username, const char* secret, void* owner,
                      char* refOut, size_t refOutSize, char* error, size_t errorSize);
} TnPlugin;

typedef const TnPlugin* (*TnGetPluginFunction)(void);

#ifdef __cplusplus
}
#endif

#endif /* TERMINOUS_PLUGIN_H */
