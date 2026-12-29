# Cloud & VMs

The Cloud & VMs plugin adds a *Cloud & VMs* tab to Termi-nous. It lists the Hyper-V virtual machines running on this PC and the machines you can reach through your cloud command-line tools: AWS Systems Manager (SSM), Azure (through Azure Bastion or the Azure CLI's own SSH) and Google Cloud (through IAP). Choosing one opens a terminal session on it, run by the matching tool. You can also save hosts of your own, mark hosts or whole regions as Production, and give them a timezone, so that the session shows a red warning and the remote clock.

New to it? Its [help](../../plugins/cloud/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `cloud.dll`, in the `plugins` folder next to `Termi-nous.exe`, and appears in **Settings > Plugins** as *Cloud & VMs* (version 1.1). It looks for machines in the background, so the tab fills in a little after Termi-nous starts.

## Requirements

- **Windows' Hyper-V**, for virtual machines on this PC. The plugin counts Hyper-V as installed when `%SystemRoot%\System32\vmms.exe` or the `Hyper-V` PowerShell module folder (`%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules\Hyper-V`) is there. It uses Windows PowerShell (`powershell.exe`) to list the machines, and `vmconnect.exe` if you choose that way of connecting. Listing machines with `Get-VM` needs Hyper-V administrator rights.
- **The AWS CLI** (`aws`), with the Session Manager plugin installed and credentials set up, for AWS SSM.
- **The Azure CLI** (`az`), signed in with `az login`, for Azure. Connections through Azure Bastion use `az network bastion ssh`; the others use `az ssh vm`, which needs the Azure CLI's `ssh` extension.
- **The Google Cloud CLI** (`gcloud`), signed in with `gcloud auth login`, for GCP IAP.

You need only the tools for what you use. The plugin finds each one on the `PATH`, or where its installer puts it:

| Tool | Looked for on the `PATH` as | Or in |
|---|---|---|
| Windows PowerShell | `powershell.exe` | `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe` |
| Virtual Machine Connection | `vmconnect.exe` | `%SystemRoot%\System32\vmconnect.exe` |
| Hyper-V Manager | (not on the `PATH`) | `%SystemRoot%\System32\virtmgmt.msc` |
| AWS CLI | `aws.exe`, then `aws.cmd` | `%ProgramFiles%\Amazon\AWSCLIV2\aws.exe`, `%ProgramFiles(x86)%\Amazon\AWSCLIV2\aws.exe` |
| Azure CLI | `az.cmd`, then `az.exe` | `%ProgramFiles%\Microsoft SDKs\Azure\CLI2\wbin\az.cmd`, and the same under `%ProgramFiles(x86)%` |
| Google Cloud CLI | `gcloud.cmd`, then `gcloud.exe` | `%LOCALAPPDATA%\Google\Cloud SDK\google-cloud-sdk\bin\gcloud.cmd`, and the same under `%ProgramFiles(x86)%` and `%ProgramFiles%` |

The tools are looked for again when the plugin loads, when you choose *Look again* or *Refresh Discovery*, and when settings.json is read again.

## Using it

Open the *Cloud & VMs* tab's menu (click the tab, or press its `Ctrl+Alt+F1` to `F12` key). It lists:

- **Each machine found**, as *+ New* and its name. Choosing one opens a session on it. A Production machine carries a **PROD** pill.
- **Your saved hosts** (see [Saved hosts](#saved-hosts)), unless the same machine was found anyway.
- ***No running VMs or cloud instances found***, when a look has finished with nothing to list. Choosing it looks again.
- ***No Hyper-V or cloud CLIs (aws, az, gcloud) found, or all turned off***, when there is nothing to look with. Choosing it opens *Cloud & VMs*.
- ***Look again***, or *Looking for VMs and cloud targets...* while a look is under way. It finds the tools again and asks each provider for its machines.
- **A row for each provider that didn't answer** the last time: *Hyper-V didn't answer (check permissions)*, *AWS SSM didn't answer (check credentials)*, *Azure CLI didn't answer (run az login)* or *GCP CLI didn't answer (run gcloud auth login)*. Choosing one looks again.
- ***Cloud Hosts, Profiles & Regions...***, which opens the [Cloud & VMs window](#the-cloud--vms-window).
- ***Hyper-V Manager...*** (marked *Windows*), when `virtmgmt.msc` is there. It opens Windows' Hyper-V Manager.

*Look again* and the rows for providers that didn't answer appear only when at least one provider is turned on and its tool was found.

### When it looks

The plugin looks for machines when it loads, when settings change, when you choose *Look again* (or the command palette's *Look for Hyper-V VMs and Cloud Targets*), and when you open the tab's menu if the last look was more than 15 seconds ago. A look runs in the background and doesn't hold up the menu; the menu fills in when it has finished. Each tool gets 15 seconds to answer before it is stopped and counted as not answering.

### What is listed

Only machines that are running are listed:

| Provider | What it asks | What counts as running | Name in the menu |
|---|---|---|---|
| Hyper-V | `powershell.exe -NoProfile -NonInteractive -Command "... Get-VM ..."` (an empty list when the `Get-VM` command isn't there) | State *Running* | `<vm> (Hyper-V)` |
| AWS SSM | `aws ssm describe-instance-information --output json`, with `--profile` and `--region` when set | `PingStatus` *Online* | `<Name or ComputerName> (<instance id>, AWS SSM)`, or `<instance id> (AWS SSM)` |
| Azure | `az vm list -d --output json`, with `--subscription` when the scope has one; then `az network bastion list --output json` to find the Bastion hosts | A power state containing *running* (or none given) | `<vm> (Azure Bastion)` or `<vm> (Azure)` |
| GCP IAP | `gcloud compute instances list --format=json`, with `--project=` when set | Status *RUNNING* | `<instance> (<zone>, GCP IAP)` |

When a machine was found through a [scope](#scopes), the scope is put in its name too, as in `web-1 (i-0abc..., prod/eu-west-1, AWS SSM)`, `app-vm (sub-prod/eastus, Azure Bastion)` or `api-1 (my-proj/us-central1-a, GCP IAP)`.

The session's tab title is the machine's name (an AWS machine's *Name* or computer name), with the scope in square brackets after it when it was found through one. A saved host's name replaces it.

### What a session runs

| Provider | Command |
|---|---|
| Hyper-V, PowerShell Direct (the default) | `powershell.exe -NoLogo -NoExit -Command "Enter-PSSession -VMName '<vm>'"` |
| Hyper-V, `"hypervMode": "vmconnect"` | `vmconnect.exe localhost "<vm>"`, which opens Hyper-V's own connection window outside Termi-nous. If `vmconnect.exe` isn't found, PowerShell Direct is used instead |
| AWS SSM | `aws ssm start-session --target <instance id>`, with `--profile` and `--region` when set |
| Azure, through Bastion | `az network bastion ssh --name <bastion> --resource-group <its group> --target-resource-id <vm id> --auth-type <type>`, with `--username` and `--subscription` when set |
| Azure, without Bastion | `az ssh vm --resource-group <group> --name <vm>`, with `--local-user` and `--subscription` when set |
| GCP IAP | `gcloud compute ssh <instance> --zone=<zone> --tunnel-through-iap`, with `--project=` when set |

The Azure CLI and Google Cloud CLI are usually `.cmd` files; those are run through `cmd.exe /c`.

### Which Azure Bastion

An Azure machine is reached through Bastion when its resource ID is known and a Bastion host can be picked for it:

1. The Bastion named in `azureBastion`, in the resource group `azureBastionResourceGroup` (or the machine's own group when that isn't set). When `azureBastion` is set, Bastion hosts aren't looked up at all.
2. Otherwise, a Bastion host found in the machine's resource group;
3. then one in the machine's location;
4. then the only Bastion host found, if there is just one.

When none fits, the session uses `az ssh vm` instead, and the name says *(Azure)* rather than *(Azure Bastion)*.

### Scopes

Without scopes, each CLI is asked once: AWS with `awsProfile` and `awsRegion` (or its own defaults), Azure in its current subscription, and GCP in `gcpProject` (or its default project).

A scope makes the plugin ask a provider once more for each profile and region you list, and can mark everything it finds there:

- **AWS SSM:** a profile, a region, or both. Each scope is one `describe-instance-information` call with that `--profile` and `--region`.
- **Azure:** a subscription, a location, or both. Each is one `az vm list` call with that `--subscription`, keeping only machines in that location when one is given.
- **GCP IAP:** a project, a zone or region, or both. Each is one `instances list` call with that `--project`, keeping only instances in that zone, or in zones of that region (`us-central1` keeps `us-central1-a`, `us-central1-b`...).

Once a provider has at least one scope, it is asked only for its scopes. A scope marked Production marks every machine found through it, and a scope's timezone is given to every machine found through it that has none of its own. A scope's marks also apply to machines that match its profile and region when they were found in other ways.

### Saved hosts

A saved host is a machine you name yourself. It is listed in the tab even when it wasn't found (for example a stopped Hyper-V machine, or an AWS instance in an account the plugin doesn't look in), as long as its tool was found. Its session runs the same command as a found machine would, with the host's own profile, region, project and user.

When a found machine matches a saved host (the same provider and target, and the same profile, region and, for Azure, resource group where both are given), the found one is listed, with the saved host's Production mark, timezone and name.

A saved host isn't listed while its provider is turned off in settings.json.

Saved hosts are kept in the host lookup list, with the hosts of the other plugins (see [Settings](#settings)). *All Hosts...* in the command palette shows them, and can change their name, Production mark and timezone, but it can't add one: only the Cloud & VMs window asks where a host runs.

### Production and timezones

A host or scope marked Production opens with the red **⚠ PRODUCTION** banner and border, and a **PROD** pill in the menu. A timezone shows that place's time at the top right of the session. See [Remote hosts and files](../remote.md) for how they look.

A saved host's own timezone wins over a scope's.

## Windows and dialogs

### The Cloud & VMs window

Opened by *Cloud Hosts, Profiles & Regions...* (in the tab's menu or the command palette), or *Configure Cloud & VMs...* on the plugin's Settings page. Its title is *Cloud & VMs*. Nothing is saved until you choose *Save*; *Cancel* throws the changes away.

**Saved and marked Cloud / VM hosts** (the upper list), with the columns *Name*, *Provider*, *Profile/Project*, *Region/Zone*, *Prod* and *Timezone*:

- ***Add...*** opens the host editor for a new host.
- ***Edit...*** (or a double-click) edits the selected host.
- ***Remove*** (or `Delete`) removes the selected host, without asking.
- ***Mark Found...*** lists the machines in the tab now (found ones and saved ones, with *[PROD]* after those marked), under *Choose a discovered host to mark with profile, region, production, or timezone:*. Choose one and *Mark...* (or double-click it) to open the host editor filled in from it: its name, provider, target, profile, region, resource group, Azure resource ID, Production mark and timezone (or a timezone suggested from its region). If a saved host with the same provider and target is there already, that one is edited instead. It is greyed out when the tab is empty.

**Discovery profiles and regions** (the lower list), with the columns *Provider*, *Profile / Project / Sub*, *Region / Zone*, *Prod* and *Timezone*:

- ***Add Scope...***, ***Edit Scope...*** (or a double-click) and ***Remove Scope*** (or `Delete`).

*Save* writes the hosts to the host lookup list (`hostLookup`) and the rest to the `cloud` key of settings.json, then looks for machines again.

### Add / Edit Cloud / VM Host

| Field | What it is |
|---|---|
| *Provider* | *AWS SSM*, *Azure*, *GCP IAP* or *Hyper-V* |
| *Name* | What the tab lists and the session is called. Left empty, it is the target. At most 100 characters. Two hosts of one provider can't share a name |
| *Target / ID* | The AWS instance ID (`i-...` or `mi-...`), Azure VM name, GCP instance name or Hyper-V VM name |
| *AWS profile* / *Subscription* / *GCP project* | The profile (`--profile`), subscription (`--subscription`) or project (`--project`). Optional. Greyed out for Hyper-V |
| *AWS region* / *Location* / *GCP zone* | The region (`--region`), the Azure location, or the GCP zone. Required for GCP, optional otherwise. Greyed out for Hyper-V |
| *Resource group* | The Azure VM's resource group. Required for Azure, greyed out for the others |
| *User* | The Azure user name (`--username` through Bastion, `--local-user` with `az ssh vm`). Greyed out except for Azure |
| *Bastion* | The Azure Bastion host to go through for this machine (`bastion`), instead of `azureBastion` or one found in its resource group. Greyed out except for Azure |
| *Resource ID* | The Azure VM's full resource ID (`/subscriptions/...`, `resourceId`), which Bastion sessions need. Filled in by *Mark Found...*. Greyed out except for Azure |
| *Timezone* | Pick from the list or type one: an IANA name such as `Europe/London`, a Windows time zone name, or a UTC offset such as `UTC+9`. Empty for none |
| *Auto* | Fills in *Timezone* from the region or zone, for the common AWS, Azure and GCP regions. When it doesn't know the region it says *No automatic timezone mapping found for that region. Pick or type one.* Greyed out for Hyper-V |
| *Production system (show warning banner)* | Marks the host as Production |

The labels of the profile and region fields change with the provider (*Profile (n/a)* and *Region (n/a)* for Hyper-V). When *OK* finds something wrong it says what, in a box titled *Cloud & VMs*, and keeps the editor open (see [Troubleshooting](#troubleshooting)).

An Azure host without a resource ID always connects with `az ssh vm`.

### Add / Edit Cloud Profile / Region Scope

| Field | What it is |
|---|---|
| *Provider* | *AWS SSM*, *Azure* or *GCP IAP* (Hyper-V has no scopes) |
| *AWS profile* / *Subscription* / *GCP project* | The profile, subscription (name or ID) or project to ask in |
| *AWS region* / *Location filter* / *GCP zone/region* | The region to ask in (AWS), or the location, zone or region to keep (Azure, GCP) |
| *Timezone* and *Auto* | As in the host editor |
| *Production scope (mark all discovered hosts as Production)* | Marks every machine found through this scope as Production |

At least one of the profile and the region is needed.

## Commands and shortcuts

| Command palette | Command name (for `keybindings`) | Default shortcut | What it does |
|---|---|---|---|
| *Look for Hyper-V VMs and Cloud Targets* | `cloud.refresh` | none | Finds the tools again and looks for machines |
| *Cloud Hosts, Profiles & Regions...* | `cloud.settings` | none | Opens the Cloud & VMs window |

You can give either one a shortcut under **Settings > Shortcuts**, or in `keybindings` in `settings.json` by its command name.

## Settings

Everything but the saved hosts is kept under the `cloud` key of `%APPDATA%\Termi-nous\settings.json`. The Cloud & VMs window edits `scopes` and the hosts; the other fields are set in the file only. A field that is missing, of the wrong type or not valid keeps its default, and a scope or host that isn't valid is left out, without a message.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `hyperv` | boolean | `true` | Look for Hyper-V machines |
| `awsSsm` | boolean | `true` | Look for AWS SSM instances |
| `azure` | boolean | `true` | Look for Azure VMs |
| `gcp` | boolean | `true` | Look for GCP instances |
| `hypervMode` | string | `"psdirect"` | `"psdirect"` (PowerShell Direct, `Enter-PSSession -VMName`) or `"vmconnect"` (Hyper-V's connection window) |
| `awsProfile` | string | none | `--profile` for AWS when there are no AWS scopes, and for saved AWS hosts without a profile |
| `awsRegion` | string | none | `--region` for AWS, in the same way |
| `azureBastion` | string | none | Always use this Bastion host (and don't look Bastion hosts up) |
| `azureBastionResourceGroup` | string | none | The resource group of `azureBastion`; the VM's own group when empty |
| `azureAuthType` | string | `"ssh-key"` | `--auth-type` for Bastion: `"ssh-key"`, `"AAD"` or `"password"` (any case) |
| `azureUser` | string | none | The user name for Azure sessions, when a saved host doesn't give one |
| `gcpProject` | string | none | `--project=` for GCP when there are no GCP scopes, and for saved GCP hosts without one |
| `gcpZone` | string | none | A zone (`us-central1-a`) or region (`us-central1`): with no GCP scopes, only instances in it are listed. Saved hosts and sessions use each instance's own zone |
| `scopes` | array | none | Scopes (below) |
| `hosts` | array | none | Saved hosts (below), where versions up to 0.1.23 kept them. Still read, and moved to `hostLookup` when Termi-nous starts or hosts are next saved |

Names are trimmed of spaces. Profile, region, subscription, project and zone values may hold only letters, digits, `-`, `_` and `.` (and `:` for GCP), must start with a letter or digit, and are at most 64 characters (90 for Azure). User names are the same, may also start with `_`, and are at most 64 characters.

Each entry of `scopes`:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `provider` | string | (required) | `"aws"`, `"azure"` or `"gcp"` (also `"awsssm"`, `"aws-ssm"`, `"gcpiap"`, `"gcp-iap"`) |
| `profile` | string | none | AWS profile, Azure subscription, or GCP project |
| `region` | string | none | AWS region, Azure location, or GCP zone or region |
| `production` | boolean | `false` | Mark everything found through it as Production |
| `timezone` | string | none | Timezone for everything found through it |

Each saved host, in `hostLookup` under `plugins` and then `cloud` (or an entry of `hosts`):

| Field | Type | Default | Meaning |
|---|---|---|---|
| `provider` | string | (required) | `"aws"`, `"azure"`, `"gcp"` or `"hyperv"` (also `"hyper-v"` and the scope forms) |
| `target` | string | (required) | AWS instance ID, Azure VM name, GCP instance name or Hyper-V VM name |
| `name` | string | the target | Name in the tab and of the session |
| `profile` | string | none | AWS profile, Azure subscription, or GCP project |
| `region` | string | none | AWS region, Azure location, or GCP zone (required for GCP) |
| `resourceGroup` | string | none | Azure resource group (required for Azure) |
| `resourceId` | string | none | Azure VM resource ID (`/subscriptions/...`), needed to connect through Bastion |
| `bastion` | string | none | Azure Bastion host to use for this host |
| `user` | string | none | Azure user name |
| `production` | boolean | `false` | Production warning |
| `timezone` | string | none | Remote timezone |

```json
"cloud": {
    "hyperv": true,
    "hypervMode": "psdirect",
    "awsSsm": true,
    "azure": true,
    "azureAuthType": "AAD",
    "gcp": true,
    "gcpProject": "my-dev-project",
    "scopes": [
        { "provider": "aws", "profile": "prod-admin", "region": "eu-west-2", "production": true, "timezone": "Europe/London" },
        { "provider": "aws", "profile": "dev", "region": "us-east-1" },
        { "provider": "gcp", "profile": "my-prod-project", "region": "us-central1", "production": true }
    ]
},
"hostLookup": [
    { "name": "payments-api", "production": true,
      "plugins": { "cloud": { "provider": "aws", "target": "i-0123456789abcdef0", "profile": "prod-admin", "region": "eu-west-2" } } },
    { "name": "jump", "timezone": "Australia/Sydney",
      "plugins": { "cloud": { "provider": "azure", "target": "jump-vm", "resourceGroup": "rg-ops", "user": "ops" } } },
    { "name": "SQL-TEST", "plugins": { "cloud": { "provider": "hyperv", "target": "SQL-TEST" } } }
]
```

A host's `name`, `production` and `timezone` belong to its record in `hostLookup`; an entry under `cloud` can have its own, which then goes before the record's.

Use *Reload settings.json* in the command palette after editing the file by hand; the plugin then finds the tools and looks again.

### Its page in Settings

The *Cloud & VMs* page (`Ctrl+Alt+Space`, then *Cloud & VMs* on the left) says *Hyper-V VMs, AWS SSM, Azure Bastion, and GCP IAP profiles, regions, saved hosts, Production flags, and timezones.* and *Stored under "cloud" in settings.json.* Its rows:

| Row | Shows |
|---|---|
| *Hyper-V VMs* | *Enabled (psdirect)* or *Enabled (vmconnect)*, or *Disabled* |
| *AWS SSM* | *Enabled*, with *\| profile:* and *\| region:* when set, or *Disabled* |
| *Azure Bastion* | *Enabled*, with *\| bastion:* when `azureBastion` is set, or *Disabled* |
| *GCP IAP* | *Enabled*, with *\| project:* and *\| zone:* when set, or *Disabled* |
| *Profile / region scopes* | How many scopes there are, then a *Scope* row for each, such as `aws profile=prod region=eu-west-2  [PROD]  (Europe/London)` |
| *Saved / marked cloud hosts* | How many saved hosts there are, then a *Host: \<name\>* row for each, such as `aws:i-0123... (prod-admin) [eu-west-2]  [PROD]` |

Its buttons:

- ***Configure Cloud & VMs...*** opens the Cloud & VMs window.
- ***Refresh Discovery*** finds the tools again and looks for machines.

## Files and programs

- **Reads and writes** only the `cloud` key of `settings.json` and its own hosts in `hostLookup`, through Termi-nous.
- **Runs, to look for machines:** `powershell.exe` (Hyper-V), `aws`, `az` and `gcloud`, each without a window, reading what they print (not their error output), and stopped after 15 seconds. They run in a job that ends them when the plugin unloads.
- **Runs, for sessions:** the commands in [What a session runs](#what-a-session-runs), in a terminal session like any other profile's.
- **Opens** `virtmgmt.msc` for *Hyper-V Manager...*.
- It writes no files of its own. The CLIs use their own credentials and configuration, such as `~/.aws`, `~/.azure` and gcloud's configuration folder.

## Security

What the CLIs print, and what settings.json holds, could be wrong, or made up by someone else. So every name that goes onto a command line is checked first, and anything that fails is left out rather than changed:

- **Hyper-V VM names:** 1 to 128 characters of letters, digits, spaces and `-`, `_`, `.`, `:`, `+`; not starting with a space or `-`, not ending with a space. No quotes, so a name can't leave the `'...'` it is put in.
- **AWS instance IDs:** `i-` or `mi-` followed by 8 to 64 hexadecimal digits.
- **AWS profiles and regions, Azure names, GCP names:** letters, digits, `-`, `_`, `.` (and `:` for GCP), starting with a letter or digit, so a value can't be taken for an option such as `--query`.
- **Azure resource IDs:** start with `/subscriptions/`, 16 to 512 characters of letters, digits, `/`, `-`, `_`, `.`, and no `..`.
- **Azure auth types:** only `ssh-key`, `AAD` or `password`.
- **User names:** letters, digits, `-`, `_`, `.`, starting with a letter, digit or `_`.
- **Timezones:** no control characters or characters a shell or command line treats specially.
- **Host names:** at most 100 characters, no control characters.

Machines whose names fail these checks are not listed. A saved host or scope that fails them isn't loaded from settings.json, and the editors refuse it with a message. Commands are started directly, not through a shell, except the CLIs' `.cmd` files, which go through `cmd.exe /c`, with every value already checked.

The plugin never stores passwords or keys; signing in is left to each CLI.

## Unloading

Untick *Cloud & VMs* in **Settings > Plugins** to unload it. It can always unload at once: a look under way is stopped (the CLIs it started are ended), and the tab, its menu, commands and Settings page go. Sessions it opened keep running, as they are ordinary terminal sessions of PowerShell or the CLIs. Tick it again to load it; it looks for machines again.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | What it means and what to do |
|---|---|
| *Hyper-V didn't answer (check permissions)* | Listing the machines failed or took over 15 seconds. `Get-VM` needs Hyper-V administrator rights: add your account to *Hyper-V Administrators*, sign out and in, then choose the row to look again |
| *AWS SSM didn't answer (check credentials)* | `aws ssm describe-instance-information` failed or took over 15 seconds, for every scope. Check `aws configure`, the profile and region, or sign in again (`aws sso login`) |
| *Azure CLI didn't answer (run az login)* | `az vm list` failed or took over 15 seconds. Run `az login`, and check the subscription |
| *GCP CLI didn't answer (run gcloud auth login)* | `gcloud compute instances list` failed or took over 15 seconds. Run `gcloud auth login`, and check the project |
| A machine is missing | Only running machines are listed (AWS: SSM *Online*). Also check the provider is turned on, the scopes cover its profile and region, and its name passes the [checks](#security). Then *Look again* |
| An Azure machine says *(Azure)* when you expected *(Azure Bastion)* | No Bastion host could be picked, or the machine's resource ID isn't known. Set `azureBastion`, or mark the found machine with *Mark Found...* so its resource ID is kept |
| *Couldn't save Cloud & VMs settings: ...* | settings.json couldn't be written; the reason follows. Nothing was changed |
| *Windows couldn't open Hyper-V Manager* | `virtmgmt.msc` didn't open |
| *No automatic timezone mapping found for that region. Pick or type one.* | *Auto* doesn't know that region. Choose a timezone from the list or type one |
| *Its window couldn't be made.* (in **Settings > Plugins**) | The plugin couldn't start. Try loading it again |

The host and scope editors refuse a value with one of these:

| Message | Why |
|---|---|
| *Enter a valid Hyper-V VM name.* | The target isn't a valid Hyper-V name |
| *Enter an AWS instance ID (such as i-0123456789abcdef0 or mi-...).* | The target isn't an instance ID |
| *Enter a valid Azure VM name.* / *Enter the Azure VM's resource group.* | The Azure target or resource group is missing or not valid |
| *Enter a valid GCP instance name.* / *Enter the GCP instance's zone (such as us-central1-a).* | The GCP target or zone is missing or not valid |
| *Invalid AWS profile name.* / *Invalid AWS region.* | |
| *Invalid Azure subscription name or ID.* / *Invalid Azure location.* / *Invalid Azure region/location.* / *Invalid Azure resource ID.* / *Invalid Azure Bastion host name.* / *Invalid Azure user name.* | |
| *Invalid GCP project ID.* / *Invalid GCP zone or region.* | |
| *Enter an AWS profile or region (or both).* (and the same for Azure and GCP) | A scope needs at least one of the two |
| *The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.* | The timezone isn't one Termi-nous can use |
| *The name is too long or has characters that can't be used.* | Over 100 characters, or a control character |
| *There is already a saved host called "..." for ...* | Two hosts of one provider can't share a name |

## Limitations

- **Only running machines** are found. A stopped machine can be listed only as a saved host, and the plugin can't start or stop machines.
- **No Hyper-V on other computers:** only the Hyper-V of this PC (`vmconnect localhost`).
- **Most settings are in the file only:** turning providers on and off, `hypervMode`, the default AWS profile and region, the GCP project and zone, and the global Azure Bastion, auth type and user have no fields in the Cloud & VMs window (a saved host's own Bastion and resource ID do).
- **Azure scopes** don't change the Bastion host, resource group or user; those come from the saved host or the global settings.
- **Each provider waits for the one before it:** looking goes through Hyper-V, AWS, Azure and GCP in turn, and through each scope in turn, up to 15 seconds each.
- **Errors are only in the log:** the menu says no more than *didn't answer*. What the CLI itself said is in the error log (*Open Error Log* in the command palette).
- **Untested** (see [remaining_tests.MD](../../remaining_tests.MD)): real AWS, Azure and GCP accounts, and a running Hyper-V VM through PowerShell Direct and `vmconnect`. The live test uses stand-in `aws.cmd`, `az.cmd` and `gcloud.cmd` scripts. No automated test opens the Cloud & VMs window or its editors, or uses scopes or saved hosts in the running program; those are covered by unit tests of the settings and command lines only.

## For developers

### Source files

| File | Its job |
|---|---|
| [CloudPlugin.cpp](../../plugins/cloud/CloudPlugin.cpp) | The plugin table (`TnGetPlugin`): finding the tools (`FindTools`), the background look on a thread of its own in a kill job (`Look`, handed back to the window thread through a `plugin::Mailbox`, `Looked`), the list shown (`RebuildShown`), the section, profiles, menu rows, commands, the Settings page (`GetSettingsTab`, `RunSettingsAction`), saving settings, and unloading |
| [CloudDiscovery.h](../../plugins/cloud/CloudDiscovery.h), [CloudDiscovery.cpp](../../plugins/cloud/CloudDiscovery.cpp) | The parts that don't need Windows: settings (`ParseCloudSettings`, `CloudSettingsToJson`), validators (`IsHyperVVmName`, `IsAwsInstanceId`, `IsAwsToken`, `IsAzureName`, `IsAzureResourceId`, `IsAzureAuthType`, `IsUserName`, `IsGcpName`, `ValidateCloudScope`, `ValidateCloudHost`), the list commands, the JSON parsers, Bastion picking (`PickAzureBastion`), session command lines, `CloudTarget` builders (`Make*Target`, `MakeSavedCloudTarget`) and Production and timezone marks (`ApplyCloudMarkings`) |
| [CloudDialog.h](../../plugins/cloud/CloudDialog.h), [CloudDialog.cpp](../../plugins/cloud/CloudDialog.cpp) | The Cloud & VMs window (`ShowCloudSettingsDialog`), the host and scope editors, and the *Mark Found...* picker, built from in-memory dialog templates |
| [cloud.vcxproj](../../plugins/cloud/cloud.vcxproj) | The Visual Studio project. It also builds `src/Json.cpp` and `src/Timezone.cpp` into the DLL. In CMake, `CloudDiscovery.cpp` is the `tn_cloud` library, shared with the tests, and `plugin_cloud` builds the DLL |

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):
  - `TestCloudDiscovery`: settings parsing and refusing flags and injected values, the validators, `.cmd`/`.bat` wrapping, Hyper-V JSON (a single object and an array, the numeric `VMState`, unsafe names skipped), PowerShell Direct and `vmconnect` commands, AWS SSM parsing and `start-session` commands, Azure VMs and Bastion matching with the `az ssh vm` fallback, GCP parsing (zone URLs, the `RUNNING` filter) and `compute ssh` commands.
  - `TestCloudProfilesAndProduction`: scopes and saved hosts read and written back unchanged, saved hosts' command lines with their own profile and region, and `ApplyCloudMarkings` passing on Production and timezones.
  - `TestTimezones`: `TimezoneForCloudRegion`, which *Auto* uses.
- **Live test:** [../../tests/live_cloud_test.py](../../tests/live_cloud_test.py) puts stand-in `aws.cmd`, `az.cmd` and `gcloud.cmd` first on the `PATH`, starts Termi-nous with Hyper-V turned off, checks that AWS SSM, Azure Bastion (picked automatically) and GCP IAP machines are listed and stopped ones aren't, opens each with `--profile` and checks the exact arguments each CLI got, then changes the GCP list and runs *Look for Hyper-V VMs and Cloud Targets* from the command palette to see the new machine.
- **Fuzzing** ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h)): `cloud-and-containers` feeds every parser (`ParseHyperVVms`, `ParseAwsSsmInstances`, `ParseAzureBastions`, `ParseAzureVms`, `ParseGcpInstances`) and `TimezoneForCloudRegion`; `settings-more` feeds `ParseCloudSettings` and `CloudSettingsToJson`.
- **Plugin contract tests** ([../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp)) load `cloud.dll` against a stand-in host, call each function with null pointers, small buffers and unknown ids, and check for leaks over repeated loading and unloading.

## License

Copyright © 2026 Luke Boland. The Cloud & VMs plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/cloud/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Containers](containers.md): shells in containers on this PC
- [SSH](ssh.md): machines you reach by address
- [Remote Desktop](rdp.md): the desktops of virtual machines
- [Remote hosts and files](../remote.md): what the *Production* mark and a timezone do, and all your hosts in one window
- [The host lookup list](scanner.md#the-host-lookup-list): the computers that the plugins share, and how they are saved
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
