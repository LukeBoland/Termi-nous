# Containers: help

How to use each part of the Containers plugin, and what it is good for. The [reference](../../docs/plugins/containers.md) has the full details.

## What it's good for

- A shell in a running Docker or Podman container, without looking up its name and typing `docker exec`.
- Starting and stopping the containers of the project you are working on.
- Starting Docker Desktop or a Podman machine when you need it, and stopping it when you want the memory back.

## How to use each function

Everything is in the *Containers* tab's menu.

| To do this | Do this |
|---|---|
| Open a shell in a container | Choose *+ New* and its name. It is `bash` where the container has it, otherwise `sh`. |
| Start or stop a container | *Start \<name\>* or *Stop \<name\>*. Stopping one ends the shells open in it. |
| Start Docker or Podman | *Start Docker* or *Start Podman*, shown when it isn't running. Docker Desktop can take a minute or two. |
| Stop Docker or Podman | *Stop Docker* or *Stop Podman*. It asks first if containers are running, as they stop too. |
| See containers started elsewhere | *Look again*, or *Look for Running Containers* in the command palette. |

One thing is started or stopped at a time; wait for the banner before the next.

## Settings

The plugin has none in `settings.json`. These, outside Termi-nous, change what it does:

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| Where the program is | `docker.exe` or `podman.exe` on the `PATH`, or in its usual folder | Docker installed only inside WSL | The plugin runs the Windows program. |
| `DOCKER_HOST` | unset, or a server you can reach, such as `ssh://me@server` | an old address left behind | The plugin asks whichever engine `docker` itself would. |
| A shortcut for the command | `"keybindings": { "containers.refresh": "ctrl+alt+k" }` | `"refresh"` | The name includes the plugin's: `containers.refresh`. |

## If something goes wrong

| What you see | What to do |
|---|---|
| *Docker and Podman aren't installed* | Install one, then press *Refresh Containers* on the plugin's Settings page. |
| *not running* though Docker is | It didn't answer within 15 seconds. Run `docker ps` in a terminal to see why, then *Look again*. |
| *Starting X didn't work: ... port is already allocated* | Another program or container has that port. Stop it, or change the port. |
| *Wait for ... to finish.* | Something is still starting or stopping. |
| *Starting Docker is taking long. ...* | Look at Docker Desktop's own window: it may be asking something. |
| The shell ends at once | The container stopped, or has neither `bash` nor `sh`. |

*Open Error Log* in the command palette shows what `docker` or `podman` said, with the time. While Docker isn't running, a line saying so is normal.
