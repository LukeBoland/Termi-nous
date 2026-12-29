# Containers

The Containers plugin adds a *Containers* tab to Termi-nous. It lists your Docker and Podman containers. Each running one can be opened as a shell inside it (bash if the container has it, sh if not), and each can be started or stopped from the tab's menu. It can also start and stop the engines themselves: Docker Desktop, and Podman's machine.

New to it? Its [help](../../plugins/containers/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `containers.dll`, in the `plugins` folder next to `Termi-nous.exe`, and appears in **Settings > Plugins** as *Containers* (version 1.0). It has no settings of its own.

## Requirements

- **Docker** or **Podman** (or both), with its command-line program. The plugin looks for:
  - `docker.exe` on the `PATH`, or in `%ProgramFiles%\Docker\Docker\resources\bin\docker.exe` (where Docker Desktop puts it);
  - `podman.exe` on the `PATH`, or in `%ProgramFiles%\RedHat\Podman\podman.exe`.
- To start and stop the engine from the tab: Docker Desktop with its `docker desktop` commands (older Docker Desktops are opened instead, see below), or a Podman machine for `podman machine`.

The engines are looked for again when the plugin loads, when settings.json is read again, and with *Refresh Containers* on the plugin's Settings page. Installing Docker or Podman while Termi-nous runs needs one of those before the tab sees it.

Each program uses its own settings for which engine to talk to, such as `DOCKER_HOST`, `CONTAINER_HOST` or its current context, as it would in a terminal.

## Using it

Open the *Containers* tab's menu (click the tab, or press its `Ctrl+Alt+F1` to `F12` key). It lists:

- **A shell in each running container**, as *+ New* and its name. Choosing it opens a session in the container. A container counts as running when its state is *running* or *restarting*.
- **Your open container sessions**, above them, as for any tab.
- **For each engine that answers:** a ***Stop \<name\>*** row for each running container and a ***Start \<name\>*** row for each one that isn't (created, exited, paused...), with its status beside it (such as *Up 3 hours* or *Exited (0) 2 days ago*); then ***Stop Docker*** or ***Stop Podman***.
- **For each engine that doesn't answer:** ***Start Docker*** or ***Start Podman***, marked *not running*.
- ***Look again***, or *Looking for containers...* while a look is under way.

When both Docker and Podman are installed, every container's name is followed by its engine, as in *web (Docker)* and *web (Podman)*, so that two of the same name can be told apart.

If neither engine is installed, the menu says *Docker and Podman aren't installed*.

### When it looks

The plugin asks each engine for its containers when it loads, when settings change, when you choose *Look again* (or the command palette's *Look for Running Containers*), and when you open the tab's menu if the last look was more than 5 seconds ago and nothing is being started or stopped. It asks in the background, one engine after the other; the menu fills in when it has finished. An engine that doesn't answer within 15 seconds, or answers with an error, counts as not running.

The question is:

```
"<engine>.exe" ps -a --no-trunc --format "{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}\t{{.State}}"
```

An engine that prints only four columns (no state) has all its containers counted as running.

### A shell in a container

The session runs:

```
"<engine>.exe" exec -it <name> sh -c "if command -v bash >/dev/null 2>&1; then exec bash; else exec sh; fi"
```

so it is bash where the container has it, and sh otherwise. The session is named after the container (with its engine when both are installed). When the container stops, the session ends.

### Starting and stopping containers

*Start \<name\>* and *Stop \<name\>* run `"<engine>.exe" start <name>` and `"<engine>.exe" stop <name>`. While it runs, the top of the menu says *Starting \<name\>...* or *Stopping \<name\>...*, and choosing another row only says *Wait for Starting \<name\> to finish.* When it has finished, a banner says *\<name\> started* or *\<name\> stopped*, or *Starting \<name\> didn't work: ...* with the engine's reason and exit code, such as *No such container: web (code 1)* or *failed to set up container networking: ... Bind for 127.0.0.1:8080 failed: port is already allocated (code 1)*, and the list is looked at again. Where docker gives the daemon's error and then a summary (*failed to start containers: web*), the daemon's error is the one shown, with *Error response from daemon:* and 64-digit ids left out so that it fits. The command is given up to 4 minutes.

### Starting and stopping the engine

| Row | Runs |
|---|---|
| *Start Docker* | `"docker.exe" desktop start --timeout 180` |
| *Stop Docker* | `"docker.exe" desktop stop --timeout 180` |
| *Start Podman* | `"podman.exe" machine start` |
| *Stop Podman* | `"podman.exe" machine stop` |

*Stop Docker* and *Stop Podman* ask first when containers are running, as they stop too: *Stop Docker? Its 2 running containers stop too, and shells open in them end.* *No* is the default.

While the command runs, the menu's top row says *Starting Docker...* (or *Stopping...*), and the engine's own *Start* and *Stop* rows are hidden. The command is given up to 4 minutes. If it worked, the plugin looks again every 3 seconds, for up to 3 minutes, until the engine answers (or stops answering), since Docker Desktop answers only a while after `docker desktop start` returns. Then a banner says *Docker started* or *Docker stopped*, or, after 3 minutes, *Starting Docker is taking long. Use Look again in a while.*

If `docker desktop start` fails (Docker Desktop from before it had that command) and `%ProgramFiles%\Docker\Docker\Docker Desktop.exe` is there, that is opened instead, as from the Start menu, and the plugin waits for Docker to answer in the same way.

If the engine's command fails, the banner gives the engine's own reason and its exit code, such as *Stopping Podman didn't work: podman-machine-default: VM does not exist (code 125)*, or *it ended with code 125* when it printed nothing, or *it took too long* after 4 minutes.

Docker Desktop and the Podman machine keep running after Termi-nous closes; the plugin only asks them to start or stop.

## Windows and dialogs

The plugin has no windows of its own. The only box is the question before stopping an engine with running containers (titled *Termi-nous*, with *Yes* and *No*).

## Commands and shortcuts

| Command palette | Command name (for `keybindings`) | Default shortcut | What it does |
|---|---|---|---|
| *Look for Running Containers* | `containers.refresh` | none | Asks the engines found for their containers again |

You can give it a shortcut under **Settings > Shortcuts**, or in `keybindings` in `settings.json`: `"containers.refresh": "ctrl+alt+k"`. Starting and stopping are in the tab's menu only.

## Settings

The plugin has no key in settings.json.

### Its page in Settings

The *Containers* page (`Ctrl+Alt+Space`, then *Containers* on the left) says *Docker and Podman container discovery, quick shell sessions, and engine start/stop controls.* and *Start/stop individual containers or Docker Desktop / Podman machine from the Containers tab menu.* Its rows:

| Row | Shows |
|---|---|
| *Detected engines* | How many engines were found (0, 1 or 2) |
| *Engine: Docker*, *Engine: Podman* | *Running (N container(s))* when it answers (counting stopped containers too), *Installed (not running)* when it doesn't, or the path of its program before the first look has finished |
| *Running containers* | How many containers can be opened as a shell |

Its button, ***Refresh Containers***, looks for the engines' programs again and asks them for their containers.

## Files and programs

- **Runs** `docker.exe` and `podman.exe`: `ps` to look, without a window, reading what it prints (not its error output), for at most 15 seconds; `start` and `stop` for containers, the same way, for at most 4 minutes; `exec -it` for a shell, in a terminal session.
- **Engine commands** (`docker desktop`, `podman machine`) run without a window, with nothing of Termi-nous's passed on to them except a temporary file for what they print. The file is made in `%TEMP%` (named `tnc*.tmp`), marked to be deleted once the last program holding it closes it; only its last 4 KB are read.
- **Opens** `%ProgramFiles%\Docker\Docker\Docker Desktop.exe` when `docker desktop start` fails.
- It reads and writes nothing in settings.json.

## Security

- **Container names** are checked before they go onto a command line: 1 to 128 characters, a letter or digit first, then letters, digits, `_`, `.` and `-`, which is what Docker and Podman allow. A container whose name doesn't pass isn't listed at all, so a name such as `-x` or `a;b` can't be taken for an option or a second command. A container with several names is listed by its first.
- **Commands** are started directly, not through a shell, with the engine's full path in quotes.
- **Looks and container commands** run in a job that ends them if the plugin unloads. Engine commands don't, as Docker Desktop must outlive the command that starts it; they are given only their output file, so a long-running program they start can't hold anything else of Termi-nous's open.
- **What an engine prints** when it fails is cleaned before it is shown: only the last line, without colour codes or other control characters, at most 200 characters.

## Unloading

Untick *Containers* in **Settings > Plugins** to unload it. It can always unload at once: a look or a container's start or stop under way is ended, and an engine command is no longer waited for (it carries on by itself, and Docker Desktop or the Podman machine keeps starting or stopping). The tab, its menu, command and Settings page go. Shells open in containers keep running, as they are ordinary terminal sessions of `docker exec` or `podman exec`.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | What it means and what to do |
|---|---|
| *Docker and Podman aren't installed* (in the menu) | Neither `docker.exe` nor `podman.exe` was found. Install one, or put it on the `PATH`, then *Refresh Containers* on the plugin's Settings page |
| *Start Docker* / *Start Podman*, marked *not running* | The engine didn't answer `ps` within 15 seconds, or answered with an error. Choose the row to start it, or start it yourself and choose *Look again* |
| *Starting Docker didn't work: ... (code N)* | `docker desktop start` failed; the engine's reason follows. If Docker Desktop is too old for `docker desktop`, it is opened instead |
| *Stopping Podman didn't work: podman-machine-default: VM does not exist (code 125)* | There is no Podman machine to stop or start, for example with a Podman remote client. Manage that engine yourself |
| *... didn't work: it took too long* | The engine's command didn't finish within 4 minutes |
| *Starting Docker is taking long. Use Look again in a while.* | The command worked, but the engine hadn't answered after 3 minutes. Choose *Look again* later |
| *Starting \<name\> didn't work: ... (code N)* | `docker start` or `podman start` failed; the engine's reason follows |
| *Wait for Starting Docker to finish.* | Something is already being started or stopped. Wait for its banner |
| A container is missing | Its name doesn't pass the [checks](#security), or it belongs to an engine context the CLI isn't pointed at. *Look again* |
| *Its window couldn't be made.* (in **Settings > Plugins**) | The plugin couldn't start. Try loading it again |

## Limitations

- **Only the default Podman machine** is started and stopped (`podman machine start` with no name).
- **Docker Desktop only:** *Start Docker* and *Stop Docker* use Docker Desktop's commands; a Docker engine without Docker Desktop (for example one in WSL) can be listed and used, but not started or stopped from the tab.
- **One thing at a time:** while a container or engine is starting or stopping, the other rows only ask you to wait.
- **A paused container** shows *Start*, which runs `start` rather than `unpause`.
- **No shell in a stopped container:** start it first.
- **Untested** (see [remaining_tests.MD](../../remaining_tests.MD)): *Start Podman* and *Stop Podman* with a real Podman machine (WSL or Hyper-V), and `podman.exe` found in `%ProgramFiles%\RedHat\Podman` (tested with the Podman remote client against Podman in Docker); *Stop* and *Start* of a Docker container and *Stop Docker* with containers running (the same rows were tested with Podman's); and Docker Desktop opened when `docker desktop` isn't there.

## For developers

### Source files

| File | Its job |
|---|---|
| [ContainersPlugin.cpp](../../plugins/containers/ContainersPlugin.cpp) | The plugin table (`TnGetPlugin`): finding the engines (`FindEngines`), looking on a thread of its own in a kill job (`Look`, `Looked`, through a `plugin::Mailbox`), the profiles and menu rows, starting and stopping on another thread (`Act`, `Acted`), engine commands run detached with only an output file inherited (`RunDetached`, `MakeOutputFile`, `ReadOutputTail`), waiting for an engine to come up or go down (a 3-second timer, up to 3 minutes), the Settings page and unloading |
| [Containers.h](../../plugins/containers/Containers.h), [Containers.cpp](../../plugins/containers/Containers.cpp) | The parts that don't need Windows: the `ps` format (`PsFormat`) and its parser (`ParsePs`), `IsContainerName`, the shell, container and engine command lines (`ShellCommandLine`, `ContainerCommandLine`, `EngineCommandLine`) and the failure text (`EngineFailure`) |
| [containers.vcxproj](../../plugins/containers/containers.vcxproj) | The Visual Studio project. In CMake, `Containers.cpp` is the `tn_containers` library, shared with the tests, and `plugin_containers` builds the DLL |

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp), `TestContainers`: `ps` output with and without the state column, several names, names refused (`-x`, `.x`, spaces, `;`, `"`, `&`), the shell, container and engine command lines, and `EngineFailure` (Go's `Error:` taken off, colour codes, control characters, blank output, the 200-character cut not splitting a UTF-8 character, 100,000 bytes of junk).
- **Live tests:**
  - [../../tests/live_containers_test.py](../../tests/live_containers_test.py), with Docker Desktop installed and stopped: *Start Docker*, then *Stop* and *Start* of a throwaway container (only when it is Docker's only container), and *Stop Docker* with the question answered. `python tests\live_containers_test.py probe` only takes a screenshot of the menu.
  - [../../tests/live_podman_test.py](../../tests/live_podman_test.py), with the Podman remote client against Podman running in Docker: the rows marked *(Docker)* and *(Podman)*, the Settings page's engines, a shell in a running container, *Start* and *Stop*, *Stop Podman* asked about (*No*, then *Yes*, and its failure message), and the service stopped and started again.
  - [../../tests/live_plugins_reload_test.py](../../tests/live_plugins_reload_test.py) unloads and loads the plugin again while Termi-nous runs.
- **Fuzzing** ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h)): `cloud-and-containers` feeds `ParsePs` and `EngineFailure`.
- **Plugin contract tests** ([../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp)) load `containers.dll` against a stand-in host, call each function with null pointers, small buffers and unknown ids, and check for leaks over repeated loading and unloading.

## License

Copyright © 2026 Luke Boland. The Containers plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/containers/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Cloud & VMs](cloud.md): virtual machines and cloud machines
- [Output Inspector](inspector.md): shows what `docker ps` and `docker inspect` print as tables and trees
- [Web Consoles](webconsoles.md): the web pages of what runs in containers
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
