# Web Consoles: help

How to use each part of the Web Consoles plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/webconsoles.md) has the full details.

## What it's good for

- The web pages you manage things with, beside the shells you manage them from: routers, NAS boxes, Proxmox, iLO or iDRAC, Grafana, Portainer.
- Equipment with a self-signed certificate, without a warning every time.
- Watching a page you are building on `http://localhost`.

It isn't a general browser: there is no address bar.

## How to use each function

| To do this | Do this |
|---|---|
| Save a page | *Web Consoles...* in the command palette, *Add...* (or *Add a web console...* in the tab's menu), fill in *Address*, *OK*, then *OK* in the list. |
| Open a saved page | Open the *Web Consoles* tab's menu and choose it. |
| Open a page once, without saving | *Web Page > Open a web page...* in the tab's menu. |
| Reload the page | *Reload* on its toolbar, or *Web Consoles: Reload Active Page* in the command palette. |
| Go back to the saved address | *Home* on its toolbar. |
| See it in your own browser | *Open in Browser* on its toolbar. |
| Change or remove a page | *Web Consoles...*, choose it, *Edit...* or *Remove*. *Remove* doesn't ask first; *Cancel* undoes it. |

## Settings: correct and incorrect values

### Each page (*Web Consoles...*, or `webConsoles` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Proxmox` | a name already used | Left empty, the address is used. |
| *Address* / `url` | `https://192.168.1.1`, `https://nas.local:5001`, `http://pve.lan:8006/` | `192.168.1.1`, `ftp://nas.local` | It starts with `http://` or `https://`. |
| | `https://[fe80::1]:8006/` | `https://fe80::1/` | IPv6 goes in brackets. |
| | `https://router.lan/` | `https://admin:secret@router.lan/` | Sign in on the page: a password here would be kept in `settings.json`. |
| | `https://nas.local:5001` | `https://nas.local:99999`, `https://my nas/` | A port is 1 to 65535, and there are no spaces. |
| *Accept this server's certificate* / `acceptUntrustedCertificate` | `true` for your own device | `true` for a public site, or for an `http://` address | It turns off the check of who the server is, for that server. `http://` has no certificate to accept. |
| *Timezone* / `timezone` | `Europe/London`, `UTC+9`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `"yes"` | Shows a red warning. |

### For every page

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Accept untrusted certificates from servers on the local network* / `webConsolesAcceptLocalNetworkCertificates` | `true` at home or in a lab, `false` on a network you share with strangers | `"no"` | On, a device on the local network is trusted without a warning. |

```json
"webConsoles": [
  { "name": "Proxmox", "url": "https://pve.lan:8006/", "production": true },
  { "name": "Remote iLO", "url": "https://ilo.example.com/", "acceptUntrustedCertificate": true }
],
"webConsolesAcceptLocalNetworkCertificates": true
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its pages here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| The connection was refused or cut off | Check the port, and that the server is running. |
| The name wasn't found | Check the spelling, or use the device's IP address. |
| The certificate isn't trusted | If it is your own device, tick *Accept this server's certificate* for it. |
| No page opens at all | The Microsoft Edge WebView2 Runtime (64-bit) is missing. Install it from Microsoft. |
| The web page stopped | Microsoft Edge WebView2, which shows the pages, ended unexpectedly. Click *Reload* to open the page again. |
| Signing in to a second account signs out the first | All the pages share one set of sign-ins. Open one of them in your own browser. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
