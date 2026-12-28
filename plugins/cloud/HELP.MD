# Cloud & VMs: help

How to use each part of the Cloud & VMs plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/cloud.md) has the full details.

## What it's good for

- A shell on an AWS, Azure or Google Cloud machine that has no public address, through SSM, Bastion or IAP.
- A shell in a Hyper-V virtual machine on this PC, even one without a network.
- Several accounts and regions in one menu, with the production ones marked in red.

## Before you start

You need only the tools for what you use:

| For | Install | Sign in |
|---|---|---|
| AWS | The AWS CLI and its Session Manager plugin | `aws configure sso` or `aws configure` |
| Azure | The Azure CLI | `az login` |
| Google Cloud | The Google Cloud CLI | `gcloud auth login` |
| Hyper-V | Windows' Hyper-V | Your account needs Hyper-V administrator rights |

## How to use each function

| To do this | Do this |
|---|---|
| Open a session on a machine | Open the *Cloud & VMs* tab's menu and choose it. Only running machines are found. |
| Look again | *Look again* in the menu, or *Look for Hyper-V VMs and Cloud Targets* in the command palette. |
| Look in another account or region | *Cloud Hosts, Profiles & Regions...*, *Add Scope...*, choose the provider, give a profile or a region, *OK*, *Save*. |
| Mark a machine as production, or give it a timezone | *Mark Found...*, choose it, *Mark...*, tick *Production system*, *OK*, *Save*. |
| Mark a whole account | Edit its scope and tick *Production scope*. |
| Save a machine by hand | *Add...*, fill in the fields for its provider, *OK*, *Save*. |
| Fill in the timezone from the region | *Auto*. |
| Open Hyper-V Manager | *Hyper-V Manager...* in the menu. |

Nothing is kept until you press *Save*.

## Settings: correct and incorrect values

Everything is under `cloud` in `settings.json`. A scope or host that breaks a rule there is left out.

### Each saved host (*Add...*, or `hosts`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Provider* / `provider` | `"aws"`, `"azure"`, `"gcp"`, `"hyperv"` | `"amazon"`, `"google"` | Only these words. |
| *Target / ID* / `target`, AWS | `i-0123456789abcdef0`, `mi-0123456789abcdef0` | `web-1`, `10.0.0.5` | The instance's ID, not its name or address. |
| the same, for the others | the VM's or instance's name | its IP address | The CLIs go by name. |
| *Resource group* / `resourceGroup` | `rg-ops` | empty for Azure | Azure needs it. |
| *GCP zone* / `region` | `us-central1-a` | `us-central1`, empty | A saved Google Cloud host needs its zone, not only the region. |
| *AWS region* / `region` | `eu-west-2` | `London` | The region's code. |
| *Resource ID* / `resourceId` | `/subscriptions/.../virtualMachines/jump-vm` | `jump-vm` | The full ID, needed for Bastion. *Mark Found...* fills it in. |
| *Bastion* / `bastion` | `hub-bastion` | its web address | The Bastion host's name. |
| *User* / `user` | `ops` | `ops@example.com` | Letters, digits, `.`, `-` and `_`. Azure only. |
| *Timezone* / `timezone` | `Europe/London`, `UTC+9`, empty | `eu-west-2`, `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |

### Each scope (*Add Scope...*, or `scopes`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `provider` | `"aws"`, `"azure"`, `"gcp"` | `"hyperv"` | Hyper-V has no accounts or regions. |
| `profile`, `region` | one or both | neither | Without either there is nothing to narrow. |

### In `settings.json` only

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `hyperv`, `awsSsm`, `azure`, `gcp` | `true`, `false` | `"off"` | Turn off what you don't use, and looking is quicker. |
| `hypervMode` | `"psdirect"`, `"vmconnect"` | `"rdp"` | `"psdirect"` is a shell, for Windows machines. `"vmconnect"` opens the machine's screen. |
| `azureAuthType` | `"ssh-key"`, `"AAD"`, `"password"` | `"key"` | How Bastion signs in. |
| `awsProfile`, `awsRegion`, `gcpProject`, `gcpZone` | `"dev"`, `"us-east-1"` | a list of several | One value, used when there are no scopes. For several, add scopes. |
| `azureBastion`, `azureBastionResourceGroup`, `azureUser` | `"hub-bastion"` | | Used for every Azure machine that doesn't have its own. |

```json
"cloud": {
  "hyperv": false,
  "scopes": [ { "provider": "aws", "profile": "prod-admin", "region": "eu-west-2", "production": true } ],
  "hosts": [ { "name": "jump", "provider": "azure", "target": "jump-vm", "resourceGroup": "rg-ops", "user": "ops" } ]
}
```

**From the host lookup list:** your saved hosts are in `hostLookup` in `settings.json`, those with a `cloud` part. *All Hosts...* in the command palette shows them with those of the other plugins. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list); it doesn't add cloud hosts itself.

## If something goes wrong

| What you see | What to do |
|---|---|
| *AWS SSM didn't answer (check credentials)* | Run `aws ssm describe-instance-information` in a terminal and read its error. Often the sign-in has expired: `aws sso login`. |
| *Azure CLI didn't answer (run az login)* or *GCP CLI didn't answer (run gcloud auth login)* | Sign in again, then *Look again*. |
| *Hyper-V didn't answer (check permissions)* | Add your account to *Hyper-V Administrators* and sign in to Windows again. |
| An AWS machine isn't listed | Its SSM agent isn't running or has no role that allows SSM, or it is in another region. |
| A saved host is missing | Its entry in `settings.json` breaks a rule above. |

*Open Error Log* in the command palette shows what the tool itself said, with the time.
