# Web Consoles

The Web Consoles plugin keeps the web pages you manage things with (a router, a NAS, Proxmox or ESXi, iLO or iDRAC, a printer, Home Assistant) one click away. Each page opens in a Termi-nous pane, in Windows' Edge WebView2, under a small toolbar with *Back*, *Reload*, *Home* and *Open in Browser*. Sign-ins are remembered between sessions.

New to it? Its [help](../../plugins/webconsoles/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `webconsoles.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds the *Web Consoles* tab to the tab bar, two commands to the command palette, and a *Web Consoles* page to the Settings dialog. Its plugin id is `webconsoles`.

## Requirements

- **The Microsoft Edge WebView2 Runtime, 64-bit.** It comes with Windows 11 and recent Windows 10. The plugin finds it on its own: it looks for `EBWebView\x64\EmbeddedBrowserWebView.dll` under `Microsoft\EdgeWebView\Application` in `%ProgramFiles(x86)%`, `%ProgramFiles%` and `%LOCALAPPDATA%`, preferring the version Edge Update has registered and otherwise taking the newest folder. No SDK or extra file ships with Termi-nous.
- **WebView2 Runtime 1.0.1245 or later** to accept a certificate Windows doesn't trust (see [Certificates](#certificates)). An older runtime still opens pages, but refuses every untrusted certificate and says so.
- **WebView2 Runtime 1.0.1185 or later** for favicons. On an older runtime pages open without them.
- **`%LOCALAPPDATA%`** set, as it always is, for the sign-in data and the saved favicons.

## Using it

### Opening a page

Open the *Web Consoles* tab. Its menu lists:

- **Each saved page**, by name, with its favicon once it has been opened (see [Favicons](#favicons)). Click one to open it in a new tab. Pages marked as production show a **PROD** pill.
- **Web Page**, to open an address once without saving it. The menu then offers *Open a web page...*, which asks for the address in the *Open a Web Page* box. The pane is named after the address, and no favicon is kept for it.
- **Add a web console...**, which opens *Web Consoles* with the editor for a new page already open.
- **Web Consoles...**, the list of saved pages.

Open web console sessions are listed in the menu too.

### The pane

A web console pane has a toolbar at the top and the page below it:

- **Back** goes to the page before, if there is one.
- **Reload** loads the page again. If WebView2 couldn't start, it tries again to start it.
- **Home** goes back to the page's saved address.
- **Open in Browser** opens the page's saved address (not the page you have moved to since) in your default browser.
- **Help** opens the plugin's help, at what to do if something goes wrong.

The right of the toolbar shows the address the page is at now, which its links and redirects can change. When a certificate of the local network was accepted (see [Certificates](#certificates)), *Certificate not checked (local network)* is shown before it. When the pane has accepted a certificate because the page allows it, it also shows **⚠ Untrusted certificate accepted** in amber, for as long as the pane is open.

Until the page has loaded, the pane shows what is happening, such as *Loading https://pve.lan:8006/...*. If WebView2 can't start, it says why there (see [Troubleshooting](#troubleshooting)). These status lines are also written, in grey, to the session's text.

Everything else is the web page itself: sign in, click and type as in a browser. There is no address bar and no *Forward* button.

- **Sign-ins are remembered.** All web consoles share one WebView2 profile, kept in `%LOCALAPPDATA%\Termi-nous\WebView2\WebConsoles`. Cookies and sign-ins stay there between sessions and restarts, and pages on the same server share them.
- **DevTools are off.** `Ctrl+Shift+J`, `Ctrl+Shift+I`, `Ctrl+Shift+C`, `F12` and *Inspect* in the page's right-click menu don't open the developer tools: the pane is not meant as a browser.
- **Production and timezone.** A page marked as production shows the red **⚠ PRODUCTION** banner and border on its pane. A page given a timezone shows the remote local time, as other hosts do (see [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones)).

### Certificates

Management pages often use a self-signed certificate, or one Windows doesn't trust for another reason (expired, the wrong name). WebView2 refuses such a page. Web Consoles excuses some of them:

- **Servers on the local network** have their untrusted certificate accepted without a warning: the toolbar only notes *Certificate not checked (local network)*. Both the page's saved address and the server asked must be on the local network. They are judged by the name or address alone; nothing is looked up. A server counts as local if it is:
  - a loopback, private or link-local IPv4 address: `127.x`, `10.x`, `172.16.x` to `172.31.x`, `192.168.x`, `169.254.x`;
  - IPv6 loopback (`::1`), unique local (`fc00::/7`, such as `fd12:3456::1`), link-local (`fe80::/10`), or an IPv4-mapped address (`::ffff:192.168.0.10`) of one of the above;
  - a name of one label, such as `nas` or `localhost`;
  - a name ending in `.localhost`, `.local`, `.lan`, `.home.arpa`, `.internal` or `.localdomain` (a trailing dot is allowed).

  A name in a public domain, such as `pve.example.com`, is not local even if it points to a local address, and neither is a name made only of digits and dots that isn't an IPv4 address (such as `1.2.3`). This applies to every request a local page makes, so an image or script from another local server is accepted too. A page on the internet that asks for something from a local server doesn't have that server's certificate accepted.

  To turn this off, untick *Accept untrusted certificates from servers on the local network without a warning* in *Web Consoles...*, or set `"webConsolesAcceptLocalNetworkCertificates": false` in `settings.json`. Each pane asks for the setting at every certificate error, so the change applies to open panes too.
- **A page's own server.** For a server elsewhere (a public name, or a server reached over a VPN), tick *Accept this server's certificate even if Windows doesn't trust it (self-signed)* for that page. Only the page's own host and port are excused: a request to another host, or to another port on the same host, is still refused. The toolbar then shows **⚠ Untrusted certificate accepted**. This needs an `https://` address.
- **Everything else is refused**, as a browser would.

While Termi-nous runs, WebView2 remembers a certificate it has accepted for that host and port, so another page on the same server opened in the meantime gets it too.

### Favicons

When a saved page loads, its icon is saved in `%LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons` and shown beside the page in the *Web Consoles* menu, both for starting it and for its open sessions.

- A page that hasn't been opened yet has no icon.
- A changed icon replaces the saved one the next time the page loads (or when the page changes it while open).
- The file is named after the page's address (16 hex digits and `.png`), so renaming a page keeps its icon, and two pages with the same address share one.
- Pages opened once with *Web Page* don't save one.

## Windows and dialogs

### Web Consoles

The list of saved pages, opened by *Web Consoles...* in the tab's menu or the command palette, or *Manage Web Consoles...* on the plugin's Settings page.

| Part | What it does |
|---|---|
| *Saved web consoles* | The pages, with columns *Name*, *Address* and *Env* (**PROD** for a production page). Double-click a row to edit it; `Delete` removes it |
| *Add...* | Opens *Add Web Console* for a new page |
| *Edit...* | Opens *Edit Web Console* for the selected page |
| *Remove* | Removes the selected page, without asking |
| *Accept untrusted certificates from servers on the local network without a warning* | `webConsolesAcceptLocalNetworkCertificates` (ticked by default) |
| *OK* | Saves the list and the box to `settings.json`, and updates the tab's menu |
| *Cancel* | Forgets every change made in the window, including additions and removals |

### Add Web Console / Edit Web Console

| Field | What it does |
|---|---|
| *Name* | Shown in the menu and on the pane. Must be unique among the pages and can't contain control characters. Left empty, the address is used |
| *Address* | The page to open. Starts filled with `https://`. Examples shown under it: `https://192.168.1.1`, `https://nas.local:5001` or `http://pve.lan:8006/` |
| *Accept this server's certificate even if Windows doesn't trust it (self-signed)* | `acceptUntrustedCertificate`; only for an `https://` address (see [Certificates](#certificates)) |
| *Timezone* | The remote timezone, typed or picked from the list (IANA names such as `America/New_York`, Windows timezone names, or a UTC offset such as `UTC+9`). Leave empty for none |
| *Production system (show warning banner)* | `production` |
| *OK* / *Cancel* | *OK* checks the page and, if something is wrong, says what in a message box and keeps the editor open |

The address must:

- start with `http://` or `https://`;
- have a host name, with no spaces or control characters, made of letters, digits, `.`, `-` and `_`;
- have no user name or password in it (`https://admin:secret@router.lan/` is refused: sign in on the page instead);
- wrap an IPv6 address in brackets, such as `https://[fe80::1]:8006/`;
- have a port, if any, from 1 to 65535.

A path, a query (`?x=1`) and a fragment (`#v1:0:18:4`) are kept as typed. Spaces around the address are removed.

### Open a Web Page

Asked for by *Web Page* > *Open a web page...*.

| Field | What it does |
|---|---|
| *Address (http:// or https://)* | The address to open once, starting as `https://`. It is checked as above |
| *Open* / *Cancel* | *Open* starts the pane |

An address opened this way never has its own certificate accepted (only the local network rule applies), and is never marked as production.

When an address or a page is refused, the box that says why has a *Help* button, which opens the plugin's help. So does `F1`. The toolbar of the pane has one too, for a page that fails to open.

## Commands and shortcuts

| Command (palette) | Action id | Default shortcut | What it does |
|---|---|---|---|
| *Web Consoles...* | `webconsoles.manage` | none | Opens the *Web Consoles* list |
| *Web Consoles: Reload Active Page* | `webconsoles.reload` | none | Reloads the page in the web console in use, like *Reload* on its toolbar. If the session in use isn't a web console, a banner says *The active pane isn't a web console.* |

Give them shortcuts in **Settings > Shortcuts**, or in `keybindings` in `settings.json`, such as `"keybindings": { "webconsoles.reload": "ctrl+alt+r" }`.

While a web page has the keyboard, the keys go to the page.

## Settings

The plugin has two settings in `%APPDATA%\Termi-nous\settings.json`.

### `webConsoles`

A list of saved pages. Termi-nous keeps them in the host lookup list (see [Where the pages are kept](#where-the-pages-are-kept)), with the same fields. Each one is an object:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `url` | The page's name. Must be unique; no control characters |
| `url` | string | (required) | The page's address, `http://` or `https://`, with any path, query and fragment. Spaces around it are removed |
| `acceptUntrustedCertificate` | boolean | `false` | Accept the page's own server's certificate (its host and port only) even when Windows doesn't trust it. Only for an `https://` address |
| `production` | boolean | `false` | Show the production warning on its pane and a **PROD** pill in the menu |
| `timezone` | string | none | The remote timezone shown at the top right of the pane: an IANA name, a Windows timezone name, or a UTC offset (`UTC+9`, `UTC-05:30`) |

Termi-nous writes only the fields that differ from their defaults.

When the list is read (at start, and when `settings.json` is read again), a page that is wrong is skipped: one with a bad address, a certificate opt-in on an `http://` address, a bad timezone, or a name already used. The first problem is shown in a banner for six seconds.

### `webConsolesAcceptLocalNetworkCertificates`

| Type | Default | Meaning |
|---|---|---|
| boolean | `true` | Accept untrusted certificates from servers on the local network without a warning. `false` leaves only each page's own `acceptUntrustedCertificate` |

### Example

```json
"webConsoles": [
  { "name": "Proxmox", "url": "https://pve.lan:8006/", "production": true, "timezone": "Europe/London" },
  { "name": "Router", "url": "http://192.168.1.1/" },
  { "name": "Remote iLO", "url": "https://ilo.example.com/", "acceptUntrustedCertificate": true }
],
"webConsolesAcceptLocalNetworkCertificates": true
```

Use *Reload settings.json* in the command palette after editing the file by hand.

The pages can also be shared with a team through a connection book, a file that *Export Connection Book to File...* in the command palette writes. A page's `acceptUntrustedCertificate` is shared with it; `webConsolesAcceptLocalNetworkCertificates` isn't.

### Where the pages are kept

Each computer is kept once in `settings.json`, in the [host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list) (`hostLookup`), which all plugins with hosts share. What this plugin has for a computer is under `"webconsoles"` in the computer's `plugins`, with the fields above. In `url`, `{host}` stands for the computer's address:

```json
"hostLookup": [
  { "name": "nas", "host": "192.168.1.20", "timezone": "Europe/London",
    "plugins": { "webconsoles": [ { "url": "https://{host}:5001/" },
                                  { "name": "Grafana", "url": "http://{host}:3000/" } ] } }
]
```

- The address, *Production* mark and timezone are the computer's, so changing them here changes them for every plugin that has it. An entry has a `name`, `production` or `timezone` of its own only where it differs. A computer with two pages here has a list of entries under `"webconsoles"`.
- Removing a page here leaves the computer in the other plugins.
- *All Hosts...* in the command palette shows every computer, and can hide one from this plugin (`"hiddenFrom": ["webconsoles"]`). What the plugin has for it is kept.
- Up to version 0.1.23 the pages were kept in a list of their own, `webConsoles`. That list is still read, so you can write it by hand: Termi-nous moves it to `hostLookup` when it next starts, or when hosts are next saved. When it moves hosts at the start, it first keeps a copy of the settings next to `settings.json`, as `settings.before-one-host-list-` with the date and time.

### The Settings page

**Settings** (`Ctrl+Alt+Space`) has a *Web Consoles* tab on the left while the plugin is loaded. It shows:

| Row | Value |
|---|---|
| *Saved pages* | How many pages are saved |
| *Local network certificates* | *accepted without a warning*, or *refused unless the page allows its own* |
| One row for each page, by name | Its address, then `[untrusted certificate allowed]`, `[PROD]` and `(timezone)` where they apply |

Its buttons are *Manage Web Consoles...*, which opens the *Web Consoles* list, and *Add Web Console...*, which opens it with the editor for a new page.

## Files and programs

| Path | What it is |
|---|---|
| `%APPDATA%\Termi-nous\settings.json` | The saved pages, in `hostLookup` (and `webConsoles` if it is there), and `webConsolesAcceptLocalNetworkCertificates`, written by the *Web Consoles* list |
| `%LOCALAPPDATA%\Termi-nous\WebView2\WebConsoles` | WebView2's data for all web consoles: cookies, sign-ins and cache. Delete it (with Termi-nous closed) to sign out of everything |
| `%LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons` | One `<16 hex digits>.png` per saved page's address. Written through a `.part` file and then renamed. Delete them to clear the icons |
| `...\Microsoft\EdgeWebView\Application\<version>\EBWebView\x64\EmbeddedBrowserWebView.dll` | The WebView2 Runtime, loaded from where Windows installed it |

**Open in Browser** hands the saved address to Windows, which opens it in your default browser.

## Security

- **Only web addresses.** An address must be `http://` or `https://`: `file:`, `javascript:`, `ftp:` and the like are refused, both in the editor and when `settings.json` is read.
- **No passwords in addresses.** An address with a user name or password (`user:pass@host`) is refused, so no password is kept in `settings.json`. Sign in on the page; WebView2 remembers the sign-in in its own data folder.
- **Certificates are excused narrowly.** A page's opt-in covers only its own host and port, never other servers it loads from. The toolbar warns for as long as the pane is open. The local network rule covers only pages that are on the local network themselves, and goes by the name or address alone, so it can't be widened by a DNS answer; turn it off with `webConsolesAcceptLocalNetworkCertificates` if you don't trust your local network.
- **DevTools are off** in the pane.
- **The production banner** marks pages that change real systems.
- **Favicons** are kept only if they are PNG data (WebView2 converts other formats) of at most 1 MiB.

## Unloading

Untick *Web Consoles* under **Settings > Plugins** to unload it at once. If web consoles are open, Termi-nous asks first (*Web Consoles has N sessions open, which will close. Unload it?*); the tabs holding them close. Each pane's WebView2 is closed and its window destroyed, and the tab, its menu, the commands and the Settings page go. Termi-nous remembers that the plugin is off (`disabledPlugins` in `settings.json`).

Your saved pages, the setting, the sign-in data and the favicons stay, and come back when you tick it again.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | Where | What it means and what to do |
|---|---|---|
| *Microsoft Edge WebView2 Runtime not found. Install WebView2 or click 'Open in Browser'.* | Pane | The 64-bit runtime wasn't found. Install the Evergreen WebView2 Runtime from Microsoft, then press *Reload* |
| *Could not load Edge WebView2 Runtime. Click 'Open in Browser' to view the page.* | Pane | The runtime's DLL was found but wouldn't load. Repair or reinstall the runtime |
| *Installed WebView2 Runtime is missing expected entry point. Click 'Open in Browser'.* | Pane | The runtime is too old or damaged. Update it |
| *Could not initialize Edge WebView2...*, *WebView2 environment failed to start...*, *Could not create WebView2 controller...*, *WebView2 controller failed to start...*, *WebView2 core failed to initialize...* | Pane | WebView2 couldn't start. Press *Reload* to try again. Check that `%LOCALAPPDATA%\Termi-nous\WebView2\WebConsoles` can be written |
| *This WebView2 Runtime is too old to accept an untrusted certificate, even on the local network; update it from https://go.microsoft.com/fwlink/p/?LinkId=2124703.* | Pane's text | The runtime is older than 1.0.1245. Pages with trusted certificates still work |
| *Couldn't watch for certificate errors, so an untrusted certificate will be refused.* | Pane's text | WebView2 wouldn't report certificate errors. Pages with untrusted certificates will be refused |
| *Accepted the untrusted certificate of ...* | Pane's text | The page's own server's certificate was accepted because the page allows it |
| The page shows WebView2's own certificate error | Pane | The certificate isn't excused: the server isn't on the local network by its name (or the local network rule is off), and the page doesn't allow its own certificate, or the request went to another host or port. Tick *Accept this server's certificate...* for the page, or use the server's local name |
| *The page couldn't be opened: the connection was refused or cut off. ...* and the like | Pane's text | The page didn't open, and why: the port, the name, the time it took or the certificate. The error log has it too |
| *The web page stopped: Microsoft Edge WebView2 ended unexpectedly. Click Reload to open it again.* | Pane | WebView2 ended. Press *Reload* |
| *That web console is no longer saved.* | Opening a tab | The page was renamed or removed since the tab was saved |
| *The active pane isn't a web console.* | Banner | *Web Consoles: Reload Active Page* was used on another kind of session |
| *The web consoles couldn't be saved: ...* | Banner | `settings.json` couldn't be written. Nothing was changed |
| *The web consoles' certificate setting couldn't be saved: ...* | Banner | The pages were saved but `webConsolesAcceptLocalNetworkCertificates` wasn't |
| *Skipped web console "...": ...*, *Skipped a second web console called "...".*, *Skipped a web console entry that isn't an object.*, *"webConsoles" in settings.json should be a list.* | Banner at start or after *Reload settings.json* | A hand-edited entry is wrong and was left out. Only the first problem is shown; fix it and reload |
| *Enter the page's address (such as https://192.168.1.1).*, *The address must start with http:// or https://.*, *The address can't contain spaces or control characters.*, *The address is missing a host name.*, *Don't put a user name or password in the address; sign in on the page instead.*, *Wrap IPv6 addresses in [brackets].*, *The IPv6 address in brackets isn't complete.*, *Only a :port can follow an IPv6 address in brackets.*, *The port in the address isn't a number.*, *The port must be between 1 and 65535.*, *The host name contains a character it can't have.* | Editor or *Open a Web Page* | The address is wrong in the way it says |
| *Give this web console a name.*, *The name can't contain control characters.*, *There is already a web console called "...".* | Editor | Change the name |
| *Only an https:// address has a certificate to accept.* | Editor | Untick the certificate box, or use `https://` |
| *The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.* | Editor | Pick one from the list |
| No icon beside a page | Menu | The page hasn't been opened since it was saved, it has no favicon, or the runtime is older than 1.0.1185 |

## Limitations

- There is no address bar and no *Forward* button; links and the page's own navigation move around. *Home* and *Open in Browser* always use the saved address.
- All pages share one WebView2 profile, so two accounts on the same server can't be signed in at once.
- Only the 64-bit WebView2 Runtime is looked for.
- The local network rule goes by names and addresses only. A local server reached by a public name, or over a VPN, needs the page's own opt-in.
- Favicons of removed pages stay in the favicon folder.
- `Delete` and *Remove* in the list don't ask; *Cancel* undoes them.

Not yet tested (from [remaining_tests.MD](../../remaining_tests.MD)):

- **DevTools off**, typed for real: `Ctrl+Shift+J`, `Ctrl+Shift+I`, `Ctrl+Shift+C` and `F12` opening nothing, and *Inspect* gone from the right-click menu.

- **A real device:** a router, NAS, Proxmox or iLO with a self-signed certificate, signing in, and the sign-in remembered after a restart.
- **Favicons from real devices:** ICO or SVG favicons, a page that changes its favicon, and a page behind a sign-in page.
- **Favicons in menus** at 150% or 200% scaling, and in the light and high-contrast themes.
- **An old WebView2 Runtime** (before 1.0.1245) and its message.
- **The toolbar's *Certificate not checked* note.**

## For developers

### Source files

| File | Job |
|---|---|
| [WcPlugin.cpp](../../plugins/webconsoles/WcPlugin.cpp) | The plugin table (`TnGetPlugin`): the section, its profiles (`page:<name>` for each saved page and `open` for *Web Page*, with `iconFile` set to the saved favicon), the section menu, variants, `OpenSession`, commands, the Settings tab (`GetSettingsTab`, `RunSettingsAction`), saving the settings, saving favicons, and `Unload` |
| [WcCore.h](../../plugins/webconsoles/WcCore.h), [WcCore.cpp](../../plugins/webconsoles/WcCore.cpp) | No Windows code: `ParseUrl`, `NormalizeUrl`, `ValidateWebConsole`, `LoadWebConsoles` / `WebConsoleToJson`, `IsLocalNetworkHost`, `DecideUntrustedCertificate` and `FaviconFileName`. Built into the static library `tn_webconsoles`, which the tests link |
| [WcView.h](../../plugins/webconsoles/WcView.h), [WcView.cpp](../../plugins/webconsoles/WcView.cpp) | `WebConsoleView`: the pane's window, toolbar and status text, and WebView2 driven through its COM interfaces declared by hand (no SDK). Finds and loads `EmbeddedBrowserWebView.dll`, calls `CreateWebViewEnvironmentWithOptionsInternal`, turns DevTools off, and reaches `ICoreWebView2_14` (certificate errors) and `ICoreWebView2_15` (favicons) through their vtable slots |
| [WcDialog.h](../../plugins/webconsoles/WcDialog.h), [WcDialog.cpp](../../plugins/webconsoles/WcDialog.cpp) | The *Web Consoles* list, the page editor and the *Open a Web Page* box, built at run time with `TemplateBuilder` |

The plugin is built by CMake as `plugin_webconsoles` (`webconsoles.dll`), from `WcPlugin.cpp`, `WcView.cpp` and `WcDialog.cpp` linked with `tn_webconsoles` (see [../../CMakeLists.txt](../../CMakeLists.txt)). It is in `Termi-nous.sln` too, as [webconsoles.vcxproj](../../plugins/webconsoles/webconsoles.vcxproj). It uses plugin API 10 (`TnProfile.iconFile`), and API 9 for the Settings tab.

Each pane's callbacks check a shared `alive_` flag, so nothing arrives after `Close`. `Unload` closes every view and unregisters the window classes `TermiNousWebConsoleView` and `TermiNousWebConsoleHost`.

### Tests

- **Unit tests:** `TestWebConsoles` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): address parsing (schemes, ports, IPv6, lower-cased hosts, refused `javascript:`, `file:`, `ftp:`, user names and bad ports), validation, saving and loading (duplicates and bad pages skipped with warnings), which hosts are on the local network (and look-alikes such as `lan.evil.com` that aren't), the certificate decision with the local network rule on and off, and favicon file names.
- **Fuzz target:** `webconsoles` in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h): `ParseUrl`, `DecideUntrustedCertificate`, `IsLocalNetworkHost` and `LoadWebConsoles` on any input. Run by `robustness_tests`, or with libFuzzer through [../../tests/run_fuzz.py](../../tests/run_fuzz.py).
- **Plugin contract:** [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) loads and unloads every plugin DLL, this one included, against a stand-in host with bad and long inputs.
- **Live tests:**
  - [../../tests/live_web_consoles_test.py](../../tests/live_web_consoles_test.py) runs its own https server with a self-signed certificate: a page off the local network refused; a `localhost` page accepted with no toolbar warning, with an image from `127.0.0.1` accepted and one from another host refused; a page allowing its own certificate accepted with the warning; the local network setting turned off; and the favicon saved and shown in the menu. It needs DNS (it uses `localtest.me` names, which lead to `127.0.0.1`) and Python's `cryptography`.
  - [../../tests/live_editors_test.py](../../tests/live_editors_test.py): a page added, edited and removed in *Web Consoles...*, and an address opened once with *Web Page*.
  - [../../tests/live_embedded_focus_test.py](../../tests/live_embedded_focus_test.py) checks that the keyboard leaves a web console's hidden web view when another tab opens.
  - [../../tests/live_embedded_still_test.py](../../tests/live_embedded_still_test.py): a web console with the host's clock over it is left alone while nothing changes, so neither flickers.
  - [../../tests/live_errors_test.py](../../tests/live_errors_test.py): `sessions` (nothing listens at the address), `webview` (WebView2 isn't installed) and `webcrash` (WebView2 is ended, and *Reload* opens the page again).
  - [../../tests/live_lifetimes_test.py](../../tests/live_lifetimes_test.py) (`console`): a web console closed while WebView2 is starting, then the plugin unloaded.
  - [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) (`every_plugin`): a computer of the host lookup list shown in *Web Consoles* and removed there, while the other plugins keep it.

## License

Copyright © 2026 Luke Boland. The Web Consoles plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/webconsoles/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [RCON](rcon.md): consoles of game servers
- [SSH](ssh.md): a shell on the same device
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones): what the *Production* mark and a timezone do
- [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list): computers that several plugins share
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
