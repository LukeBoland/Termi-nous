# TFTP Server: help

How to use each part of the TFTP Server plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/tftp.md) has the full details.

**TFTP has no passwords.** Anyone who can reach the server can read the folder, and add to it while uploads are allowed. Serve a folder made for the purpose, and stop the server when you have finished.

## What it's good for

- Sending firmware to switches, routers, access points and phones: `copy tftp: flash:` on many of them.
- Saving a device's configuration to this PC: `copy running-config tftp:`.
- Recovering a device from its boot loader, which often knows only TFTP.
- Starting computers from the network, together with a DHCP server that points at this PC.

## How to use each function

| To do this | Do this |
|---|---|
| Start the server | *TFTP Server...* in the command palette, choose the *Folder*, then *Start*. The status line shows the address and port. |
| Give a device a file | Put the file in the folder, and ask for it by name on the device, using this PC's address. |
| Take a file from a device | Tick *Let devices upload files to the folder* before starting. |
| Let new files replace old ones | Tick *Let uploads replace files that are already there*. Off, an upload with a name already there is refused. |
| Let other computers in | *Allow through Windows Firewall...* (needs an administrator). The same button removes the rule. |
| See the transfers | The list in the window: device, file, progress and result. *Clear finished* tidies it. |
| Stop the server | *Stop* in the window, or *Stop TFTP Server* in the command palette. Closing the window doesn't stop it. |

The server doesn't start again by itself when Termi-nous does.

## Settings: correct and incorrect values

The window saves these each time you press *Start*. In `settings.json` they are under `tftp`.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Folder* / `folder` | `C:\Users\me\TFTP` | `C:\`, your user folder | Everything in it, subfolders too, can be read by any device. In `settings.json`, write each `\` twice. |
| *Listen on* / `address` | `0.0.0.0` (all networks), `127.0.0.1` (this PC only), one of this PC's addresses | `localhost`, `fd00::1`, the device's address | An IPv4 address of this PC. |
| *Port* / `port` | `69` | `0`, `70000` | 1 to 65535. Nearly every device expects 69. |
| *Let devices upload* / `allowUploads` | `true` while saving configurations, otherwise `false` | `"yes"` | Fewer surprises when it is off. |
| *Let uploads replace* / `allowOverwrite` | `false` | `true` with firmware in the folder | A wrong command on a device could replace the file. |

```json
"tftp": { "folder": "C:\\Users\\me\\TFTP", "address": "0.0.0.0", "port": 69, "allowUploads": true, "allowOverwrite": false }
```

## If something goes wrong

| What you see | What to do |
|---|---|
| The server doesn't start | Another TFTP server may have the port, or the saved address isn't this PC's any more. The status line gives the reason. |
| Devices time out, and nothing shows in the list | The firewall is stopping them, or the device is using another of this PC's addresses. |
| *Failed:* and that the file isn't there | Check the name, capitals and subfolder the device asked for, shown in the *File* column. |
| An upload is refused | Uploads are off, or the file is already there and replacing is off. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
