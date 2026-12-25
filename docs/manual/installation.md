# Installation {#installation}

Integra OBC is published as packages for Linux, Windows and macOS on the
[releases page](https://github.com/mattu77/integra-obc/releases). Every package holds all
four programs — OBC Editor, OBC Renderer, OBC Database (with its tray) and OBC Control —
and the plugins. The plugin SDK is a separate, optional package (`integra-obc-sdk`).

## Requirements {#installation-requirements}

* A 64-bit computer: x86-64, or arm64 for Macs with Apple silicon.
* A graphics card with a Vulkan driver or OpenGL 3.3 (Linux, Windows); Metal on macOS.
  The renderer tries Vulkan first and falls back to OpenGL.
* Linux: Fedora 44 or 45, Ubuntu 26.04 or 24.04, Arch Linux, or another distribution as
  new as Ubuntu 24.04 for the AppImage.
* Windows 10 or 11, 64-bit.
* macOS 15 or newer on Intel Macs, macOS 27.2 or newer on Apple silicon.

The programs talk to each other over TCP. On one machine nothing has to be configured;
across machines see [Network ports](#installation-ports).

## Which file to download {#installation-files}

`<version>` is the release number, for example `0.1.16`.

| System | File |
|---|---|
| Fedora 44 | `integra-obc-<version>-1.fc44.x86_64.rpm` |
| Fedora 45 | `integra-obc-<version>-1.fc45.x86_64.rpm` |
| Ubuntu 26.04 | `integra-obc_<version>-1ubuntu26.04_amd64.deb` |
| Ubuntu 24.04 | `integra-obc_<version>-1ubuntu24.04_amd64.deb` (carries its own Qt and FFmpeg) |
| Arch Linux | `integra-obc-<version>-1-x86_64.pkg.tar.zst` |
| Other Linux | `IntegraOBC-<version>-x86_64.AppImage` |
| Windows | `IntegraOBC-<version>-setup.exe` |
| macOS, Apple silicon | `integra-obc-<version>-macos-arm64.dmg` |
| macOS, Intel | `integra-obc-<version>-macos-x86_64.dmg` |

The SDK packages are named the same way with `integra-obc-sdk`. `SHA256SUMS.txt` on the
release page lists the checksum of every file; check a download with
`sha256sum -c SHA256SUMS.txt --ignore-missing` (Linux) or `shasum -a 256 <file>` (macOS).

## Linux {#installation-linux}

### Fedora (.rpm) {#installation-fedora}

Install the package with its dependencies:

```sh
sudo dnf install ./integra-obc-<version>-1.fc44.x86_64.rpm
```

An update is installed the same way: `dnf` replaces the older version.

### Ubuntu (.deb) {#installation-ubuntu}

```sh
sudo apt install ./integra-obc_<version>-1ubuntu26.04_amd64.deb
```

The Ubuntu 26.04 package uses the system's Qt and FFmpeg. Ubuntu 24.04's Qt is older than
OBC needs, so the 24.04 package carries its own Qt and FFmpeg under `/opt/integra-obc`;
the programs are linked into `/usr/bin` and the menu entries are the same.

### Arch Linux {#installation-arch}

Install the attached package with pacman:

```sh
sudo pacman -U integra-obc-<version>-1-x86_64.pkg.tar.zst
```

Or build it from the release tag: the `PKGBUILD` in the source tree's `packaging/arch`
folder builds both packages with `makepkg -si`.

### AppImage {#installation-appimage}

The AppImage runs on distributions as new as Ubuntu 24.04 and carries its own Qt and
FFmpeg. Make it executable and start it:

```sh
chmod +x IntegraOBC-<version>-x86_64.AppImage
./IntegraOBC-<version>-x86_64.AppImage
```

Without arguments it starts OBC Editor. To start another program, name it first:

```sh
./IntegraOBC-<version>-x86_64.AppImage obc-db serve
./IntegraOBC-<version>-x86_64.AppImage obc-db-tray --show
./IntegraOBC-<version>-x86_64.AppImage obc-renderer
./IntegraOBC-<version>-x86_64.AppImage obc-control
```

A symbolic link named after a program (for example `obc-control`) pointing at the image
starts that program too. The AppImage installs no menu entries and no services.

### After installing on Linux {#installation-linux-menu}

The packages add these entries to the applications menu:

| Menu entry | What it starts |
|---|---|
| **OBC Editor** | `obc-editor --engine spawn`: the editor with a renderer of its own |
| **OBC Database** | `obc-db-tray --show`: the database's tray icon; it offers to create a database the first time |
| **OBC Control** | `obc-control` |
| **OBC Renderer** | `obc-renderer --mode onair`: a renderer on air with its console, for play-out machines |

Start [OBC Database](#installation-first-start) first, then OBC Editor.

The packages also install a systemd user unit for renderers that run without a desktop
session, `/usr/share/obc/systemd/obc-renderer@.service`; see
[Running the renderer as a service](#installation-renderer-service).

## Windows {#installation-windows}

Run `IntegraOBC-<version>-setup.exe` as an administrator. The installer asks for:

1. **The licence** (GNU GPL, version 3).
2. **The installation folder**, by default `C:\Program Files\Integra OBC`.
3. **The components:**
   * *OBC Editor, Renderer, Database and Control* — always installed;
   * *OBC Database Windows service* — registers OBC Database as a Windows service (see
     below). Leave it on unless the database runs on another machine.
4. **The database** (only with the service, and only when this computer has no database
   yet): the password of the database's **Admin** user, twice, and whether to add the
   **demo content** — a `Demo` folder with sample scenes.

The last page offers to start OBC Database. The Start menu gets an **Integra OBC** folder
with **OBC Editor** (which starts its own renderer), **OBC Control**, **OBC Database**
(the tray icon), **OBC Renderer** (on air, for play-out machines) and **Uninstall
Integra OBC**.

### The OBC Database service {#installation-windows-service}

The service is called **OBC Database**. It runs as the LocalService account, starts
automatically (delayed) with Windows, opens its ports in the Windows firewall and keeps
its data in `%ProgramData%\OBC\db`. The tray icon (**OBC Database** in the Start menu)
shows its state and starts or stops it. From an administrator's command prompt the
service is managed with:

```bat
"C:\Program Files\Integra OBC\bin\obc-db.exe" service install --start
"C:\Program Files\Integra OBC\bin\obc-db.exe" service uninstall
```

### Silent installation {#installation-windows-silent}

`IntegraOBC-<version>-setup.exe /S` installs without questions. The database is created
only when the environment holds its Admin password: set `OBC_DB_ADMIN_PASSWORD` (and
`OBC_DB_DEMO=1` for the demo content) for the installer's process. `/D=<folder>`, as the
last argument, chooses another installation folder.

### Updating and uninstalling on Windows {#installation-windows-update}

Run the setup program of the new version over the old one: the programs are replaced and
the database stays. **Uninstall Integra OBC** (or *Apps* in the Windows settings) removes
the programs and the service; the database in `%ProgramData%\OBC\db` is kept.

## macOS {#installation-macos}

Open the disk image for your Mac — `arm64` for Apple silicon, `x86_64` for Intel — and drag
**OBC Editor** and **OBC Control** to the *Applications* folder.

**OBC Editor.app** holds the whole installation: the editor, OBC Renderer (`obc-renderer`),
OBC Database (`obc-db`) and its tray (`obc-db-tray`) are in `OBC Editor.app/Contents/MacOS`,
the plugins in `Contents/Resources/plugins`. **OBC Control.app** is separate, so that an
operator's Mac can have only OBC Control.

The apps are signed ad hoc, not notarised: the first start is blocked. Open
*System Settings → Privacy & Security* and choose **Open Anyway** for the app (once for
each app).

The database server and its tray are started from a terminal:

```sh
"/Applications/OBC Editor.app/Contents/MacOS/obc-db-tray" --show
"/Applications/OBC Editor.app/Contents/MacOS/obc-db" serve
```

OBC Editor started from the Finder, the Dock or Launchpad starts a renderer of its own
(as `--engine spawn` does on the other systems).

## The first start {#installation-first-start}

1. **Start OBC Database** (the *OBC Database* menu entry; on macOS the tray command above).
   On a computer without a database it asks whether to create one, whether to add the
   demo content, and for the password of the **Admin** user. The tray icon then starts
   the server and opens the web interface in the browser. On Windows the installer has
   already created the database.
2. **Start OBC Editor.** It starts its own renderer, connects to the database on the same
   computer and asks for the database user and password (*Admin* and the password you
   chose). Tick *Remember password* to log in automatically next time.
3. With the demo content, the **Asset View** at the bottom of the editor shows the `Demo`
   folder: double-click a scene to open it.

![OBC Editor after the first start, with the demo scene open](images/editor-main-window.png){width=100%}

The [user interface tour](#editor-ui) explains the editor's window.

### Creating the database from the command line {#installation-db-command-line}

On a server without a desktop, create and start the database with `obc-db` itself:

```sh
obc-db init --demo        # prints a generated Admin password
obc-db serve              # or: obc-db service install --start
```

`obc-db init` generates the Admin password and prints it once; to choose it, put it in the
environment variable `OBC_DB_ADMIN_PASSWORD` for that command, or give it on a file
descriptor with `--admin-password-fd`. It is never taken from the command line.

`obc-db service install --start` installs and starts a systemd user service on Linux;
`--linger` keeps it running without a login, `--system` makes it a system service. The
database is kept in `~/.local/share/obc-db` (Linux and macOS) or `%ProgramData%\OBC\db`
(Windows); `--data-dir` or the `OBC_DB_DATA` environment variable choose another folder.
The [OBC Database](#database) chapter has the details.

### Running the renderer as a service {#installation-renderer-service}

An on-air renderer on Linux can run as a systemd user service, one per instance:

```sh
mkdir -p ~/.config/systemd/user
cp /usr/share/obc/systemd/obc-renderer@.service ~/.config/systemd/user/
systemctl --user enable --now obc-renderer@1
```

The instance number selects the configuration file (`~/.config/Integra/obc-renderer.conf`
for instance 1, `obc-renderer-<n>.conf` for the others). See [OBC Renderer](#renderer).

## Network ports {#installation-ports}

| Port (TCP unless noted) | Program | Use |
|---|---|---|
| 6100 | OBC Renderer | the command port (control systems, OBC Control) |
| 6999, 6998 | OBC Renderer | the editor's connection to an on-air renderer (`--gui-port`, `--gui-binary-port`); a renderer started by the editor uses them too when they are free, otherwise free ports |
| 7476 (UDP) | OBC Renderer | command feedback |
| 19396, 19397 | OBC Database | the database protocol (naming service and server) |
| 19399 | OBC Database | the web interface |

Open them in the firewall of a machine that others connect to. The Windows service opens
the database's ports itself.

## Updates {#installation-updates}

OBC Editor looks for a newer release when it starts and says so in a message; **About OBC
Editor → Check for Updates** asks at any time. Set the environment variable
`OBC_NO_UPDATE_CHECK=1` to turn the look at start-up off. Install a new version over the
old one: settings and the database are kept.

## The plugin SDK {#installation-sdk}

The `integra-obc-sdk` package (rpm, deb, Arch) holds the headers, the CMake package and
`obc-plugin-check` for writing plugins. It is needed only to build plugins; see
[Writing plugins](#plugins-sdk).

## Uninstalling {#installation-uninstall}

| System | Command |
|---|---|
| Fedora | `sudo dnf remove integra-obc` |
| Ubuntu | `sudo apt remove integra-obc` |
| Arch Linux | `sudo pacman -R integra-obc` |
| AppImage | delete the file |
| Windows | **Uninstall Integra OBC** in the Start menu |
| macOS | move **OBC Editor** and **OBC Control** from *Applications* to the Bin |

The database and the settings stay. The database is in the data folder named under
[Creating the database from the command line](#installation-db-command-line); the
settings of the programs are in `~/.config/Integra` (Linux), in `~/Library/Preferences`
(macOS, the files whose names start with `com.integra`) or under the registry key
`HKEY_CURRENT_USER\Software\Integra` (Windows). Delete them by hand to remove everything.
