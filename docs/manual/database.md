# OBC Database {#database}

OBC Database is the asset server of Integra OBC: it keeps scenes, images, fonts, geometries,
materials and the other assets, and serves them to OBC Editor, OBC Renderer, OBC Control and
other compatible clients. It speaks the Graphic Hub protocol, so the clients of that family
log in to it as they would to a Graphic Hub ([Clients](#database-clients)).

It has three parts:

* **`obc-db`**, the server and its command-line tool: `obc-db serve` runs the server,
  the other commands create a database, manage users, back up, import, export and check
  it ([below](#database-server)).
* **`obc-db-tray`**, the **tray icon** on the desktop: it shows whether the server runs,
  starts and stops it, and opens the web interface ([The tray](#database-tray)).
* **The web interface**, served by the server itself on `http://127.0.0.1:19399`: the
  content of the database, users and groups, sessions, the journal and the log, backups,
  imports, maintenance and the settings ([The web interface](#database-web)).

A database lives in one **data folder** ([The data folder](#database-data)). One server
serves one data folder; several servers can run on one computer, each with its own data
folder and ports.

## The server (`obc-db`) {#database-server}

`obc-db serve` starts the server for the data folder given by `--data-dir`, else by the
environment variable `OBC_DB_DATA`, else the platform's default folder
([The data folder](#database-data)). The tray starts it this way, and so does the service of
[Running as a service](#database-service).

```
obc-db serve                       # the default data folder, the ports of obc-db.conf
obc-db serve --data-dir /srv/obc-db
obc-db serve --data-dir ~/test-db \
    --naming-port 29396 --server-port 29397 --http-port 29399
```

At the start the server takes the data folder for itself (a second server on the same
folder stops with exit code 2), reads [obc-db.conf](#database-config), finishes or undoes
saves that a crash interrupted, checks the free disk space (below
`storage.min_free_mb` it starts **read-only**), opens the web interface and then the
naming and server ports. It logs `OBC Database <version> serving <folder>` once it is
ready. The server always runs in the foreground of the terminal or service that started
it; its messages go to the terminal and to the [log file](#database-logs).

**Stopping.** Ctrl+C in its terminal, SIGTERM, `obc-db stop`, **Stop server** in the tray or
on the web Dashboard stop it cleanly: the connected clients are told, saves that are
under way get `server.shutdown_grace` seconds (10) to finish, then the server closes its
ports and the data folder. A second stop request stops it at once.

**Restarting.** `obc-db restart`, **Restart server** in the tray and **Restart** on the
Dashboard run the server again with the same arguments and process. After an update the
restarted server is the new program file. Clients see their connection break and log in
again.

The admin commands (`status`, `user`, `group`, `config`, `backup`, `trash`, `check` and the
imports and exports) talk to a running server through its control socket (a named pipe on
Windows), which only the owner of the data folder can open. When no server runs, they open
the data folder directly.

Passwords are never command-line arguments: `obc-db` reads them from a file descriptor
(`--password-fd`, `--admin-password-fd`), asks for them with the echo off, or, for `init`
only, takes `OBC_DB_ADMIN_PASSWORD` from the environment (and removes it at once).

### Commands {#database-commands}

`obc-db --help` lists the commands and options; `obc-db import-hub --help` the options of
the hub import. The [command-line reference](#command-line-db) has all programs.

| Command | Meaning |
|---|---|
| `serve` | Runs the server ([above](#database-server)). |
| `init` | Creates a new database in the data folder: the files, the configuration file, the **Admin** user ([Creating a database](#database-init)). |
| `status [--json]` | Whether a server runs on the data folder: its version, process id, ports, web address, sessions, uptime and read-only state. `--url http://host:19399` asks the `/health` address of a server elsewhere instead. Exit code 5 when none runs. |
| `stop` | Stops the server of the data folder and waits until it is gone. |
| `restart` | Restarts it ([above](#database-server)) and waits until it answers again. |
| `config list` | Prints every configuration key with its value (`section.key = value`). |
| `config get <section.key>` | Prints one value, for example `obc-db config get http.port`. |
| `config set <section.key> <value>` | Writes one value into `obc-db.conf`, keeping its comments; says when the change needs a restart. |
| `user list [--json]` | The users: id, nick name, full name, group, rights mask and status. |
| `user add <nick>` | Adds a user. `--group` (id or name), `--rights 0x0133`, `--full-name`, `--id`; the password from `--password-fd`, a prompt, or none yet with `--no-password` (the user must get one before logging in). |
| `user passwd <nick>` | Sets a user's password (`--password-fd` or a prompt). |
| `user disable <nick>`, `user enable <nick>` | A disabled user cannot log in; nothing of the user is removed. |
| `user delete <nick> [--new-owner <id>]` | Deletes a user. A user who owns folders or files needs `--new-owner`: that user gets them. |
| `group list [--json]` | The groups: id, name, default rights, status and members. |
| `group add <name> [--rights <mask>] [--id <n>]` | Adds a group. |
| `group delete <name>` | Deletes an empty group. |
| `service install`, `service uninstall`, `service status` | Installs, removes or shows the system service ([Running as a service](#database-service)). |
| `install-service` | The same as `service install --user`. |
| `web-link` | Prints a one-time address that opens the web interface logged in as `http.local_user` (Admin). It works once, for 60 seconds, from this computer only. |
| `import-via <file.via>` | Imports an archive ([Importing and exporting](#database-import-export)). |
| `import-vdb <folder or file.vdb> --to /path` | Imports `.vdb` files. |
| `import-hub --host <host>` | Copies the content of another Graphic Hub or OBC Database, read-only on the other side. |
| `export-via --from /path --to <file.via>` | Exports folders or files into an archive. |
| `export-vdb --from /path --to <folder>` | Exports them as `.vdb` files with a `tree.json`. |
| `backup [--to <folder>]` | Makes a restore point now ([Backup and restore](#database-backup)). |
| `backups` | Lists the restore points. |
| `restore <restore point> --to <new folder>` | Builds a new data folder from a restore point and checks it. |
| `trash list`, `trash restore <id> [--folder /path]`, `trash purge [<id>] [--older-than-days <n>]` | The deleted files ([Maintenance](#database-maintenance)). |
| `check [--fix]` | Checks the whole database; `--fix` removes leftovers and rebuilds derived data, never content. Exit code 10 when it finds problems. |
| `version` | Prints the version and the protocol version. |

### Options {#database-options}

| Option | Meaning |
|---|---|
| `--data-dir <folder>` | The data folder (default `OBC_DB_DATA`, else the [platform default](#database-data)). Every command takes it. |
| `--foreground` | `serve`: runs in the foreground. The server always does; the option is accepted for service managers. |
| `--log-level <level>` | `serve`: `error`, `warning`, `info`, `debug` or `trace` instead of `log.level`. |
| `--naming-port <port>`, `--server-port <port>` | `serve`: the naming and server ports instead of `server.naming_port` and `server.server_port`. |
| `--listen <addresses>` | `serve`: the addresses of those two ports (comma list) instead of `server.listen`. |
| `--http-port <port>`, `--http-listen <addresses>` | `serve`: the web interface's port and addresses instead of `http.port` and `http.listen`. |
| `--no-http` | `serve`: no web interface (and no `/health` address). |
| `--ready-fd <fd>` | `serve`: writes `READY` to this file descriptor once the ports are open (for programs that start the server). |
| `--service`, `--control-sid <sid>` | `serve` on Windows: set by the Windows service; not for manual use. |
| `--admin-password-fd <fd>` | `init`: reads the Admin password from this file descriptor. |
| `--server-name <name>` | `init`: the server name clients look up (default `VizDbServer`). |
| `--demo` | `init`: adds the demo content, a `/Demo` folder with sample scenes and images. `OBC_DB_DEMO=1` does the same. |
| `--root-id <id>` | `init`: the id of the root folder (to match another database's). |
| `--fixture`, `--pbkdf2-iterations <n>` | `init`: used by the automated tests only. |
| `--json` | `status`, `user list`, `group list`: JSON instead of text. |
| `--url <url>` | `status`: asks the `/health` address of this server instead of the local one. |
| `--group <group>`, `--rights <mask>`, `--full-name <name>`, `--id <n>` | `user add`, `group add`: the new user's or group's group, rights mask (hexadecimal, as `0x0133`), full name and id. |
| `--password-fd <fd>` | `user add`, `user passwd`: reads the password from this file descriptor. |
| `--no-password` | `user add`: the user has no password yet. |
| `--new-owner <id>` | `user delete`: the user who gets the deleted user's folders and files. |
| `--user`, `--system` | `service`: a systemd user service (default) or a system service. |
| `--unit-dir <folder>` | `service`: writes the unit file into this folder instead of the systemd default. |
| `--start` | `service install`: also starts the service. |
| `--linger` | `service install --user`: lets the user's services start at boot, without a login. |
| `--no-systemctl` | `service`: only writes or removes the unit file. |
| `--dry-run` | `service`: prints what would be done, changes nothing. |
| `--no-firewall` | `service` on Windows: leaves the firewall alone. |
| `--to <path>` | `import-vdb`, `import-via`: the target folder in the database; `export-via`: the archive file; `export-vdb`: the folder; `backup`: the backup folder; `restore`: the new data folder. |
| `--from <path>` | `export-via`, `export-vdb`: a folder or file to export (repeatable; default everything). |
| `--mode <mode>` | `import-via`: `rebuild`, `under-target` or `target-only` (default `rebuild`; [the modes](#database-import-export)). |
| `--overwrite <how>` | `import-via`: `overwrite`, `skip` or `duplicate` for files that exist already (default `overwrite`). |
| `--with-references` | `export-via`: also the files the exported files use. |
| `--all-links` | `export-via`: every folder a file is linked into, not only those inside the exported folders. |
| `--id <id>`, `--name <name>`, `--ref <id>`, `--no-refs` | `import-vdb` of one file: the new file's id, its name, its references (repeatable) instead of those stored in the file, or none. |
| `--folder <path>` | `trash restore`: the folder for a file whose folders are gone. |
| `--older-than-days <n>` | `trash purge`: only files deleted more than *n* days ago. |
| `--fix` | `check`: repairs what can be repaired without touching content. |

### Exit codes {#database-exit-codes}

| Code | Meaning |
|---|---|
| 0 | Done. |
| 1 | A usage error: an unknown command or option, a missing argument, an action the server refused. |
| 2 | The data folder is in use by another server (or one that does not answer). |
| 3 | The data folder is not a valid database, or cannot be created. |
| 4 | A port cannot be opened (another program uses it). |
| 5 | No server answers (`status`, `web-link`). |
| 10 | `check` found problems. |

## Creating a database {#database-init}

**From the tray.** The menu entry **OBC Database** starts `obc-db-tray --show`. On a
computer without a database it asks whether to create one, with the demo content or
without:

![Creating a database: the first question](images/database-first-run.png){width=70%}

then for the **Admin** user's password, twice:

![The Admin password](images/database-first-run-password.png){width=40%}

The tray then creates the database in the default data folder and starts the server. The
password goes to `obc-db init` through its environment, never on a command line, and is
not stored anywhere but as a salted hash in the database. **Add the demo content** puts a
`/Demo` folder with sample scenes, images and fonts into the new database; it can be
deleted like any other folder.

**From the command line** (a server without a desktop, an installer):

```
obc-db init --demo                    # generates the Admin password and prints it once
obc-db init --admin-password-fd 3 3<password-file
OBC_DB_ADMIN_PASSWORD=… obc-db init   # for installers
```

`init` refuses a folder that already holds a database. A new database has:

| Item | Meaning |
|---|---|
| User **Admin** (id 1) | The administrator, in the group **Administrator**. It can do everything, and it is the user of the one-time web login (`http.local_user`). It cannot be deleted. |
| Group **Administrator** (id 1) | The administrators' group: its members have every right ([Users, groups and rights](#database-users)). |
| User and group **Guest** (id 9999) | Kept for compatibility with older clients. The user is disabled and has no password. |
| The root folder | Shown as `/`; projects and folders go below it. |
| `obc-db.conf` | The [configuration file](#database-config), every key at its default and commented. |

The server name is `VizDbServer` (the name clients of this family look for) unless
`--server-name` says otherwise.

## The data folder {#database-data}

| System | Default data folder |
|---|---|
| Linux | `~/.local/share/obc-db` (`$XDG_DATA_HOME/obc-db`); the system service: `/var/lib/obc-db` |
| macOS | `~/.local/share/obc-db` when `XDG_DATA_HOME` is set, else `~/Library/Application Support/obc-db` |
| Windows | `%ProgramData%\OBC\db` (the service and the tray use the same folder) |

`OBC_DB_DATA` or `--data-dir` choose another folder. Inside it:

| Entry | Meaning |
|---|---|
| `meta.sqlite` | The metadata: folders, files and their links, users, groups, keywords, sessions' locks, the journal. |
| `blobs/` | The content of every file and revision, one file per content (identical content is stored once). Moved with `storage.blob_dir`. |
| `obc-db.conf` | The [configuration file](#database-config). |
| `INSTANCE` | The database's instance id (a restored copy gets a new one). |
| `backups/` | The restore points ([Backup and restore](#database-backup)); `backup.dir` moves them. |
| `exports/` | Archives made on the web page wait here for download. |
| `staging/` | Uploads and saves in progress. |
| `logs/` | `obc-db.log` and its rotated copies ([Logs](#database-logs)). |
| `run/` | The lock of the running server and its control socket. |

Do not change the files while the server runs, and do not copy them as a backup: a copy of
a running database can be inconsistent. Use **Back up now** or `obc-db backup`, which take a
consistent copy while the server keeps serving.

## The tray {#database-tray}

The tray icon shows the state of the server of one data folder and controls it. **OBC
Database** in the desktop's menu starts it (`obc-db-tray --show`); **Start at login** in
its menu starts it with the desktop session. A second tray for the same data folder only
opens the web interface of the first one.

The tray starts and stops the server in the way the computer runs it:

| Mode | Meaning |
|---|---|
| Child process | The tray runs `obc-db serve` itself. The server keeps running when the tray quits. |
| systemd user service | Linux, when the `obc-db` user service is installed for this data folder: the tray uses `systemctl --user start`, `stop`, `restart`. |
| Windows service | Windows, when the **OBC Database** service is installed: the tray uses the Service Control Manager and asks for administrator rights (UAC) when the user lacks them. When the service's control channel is closed to this user, the tray reads the server's `/health` address instead. |

A click on the icon opens the web interface when the server runs; otherwise it shows the
state in a notification. The right button opens the menu:

![The tray menu of a running server](images/database-tray-menu.png){width=40%}

| Entry | Meaning |
|---|---|
| ● *state* — *server* (*n* sessions) | The state of the server, its name and the number of connected sessions, or why it is not running. Not an action. |
| **Open web interface** | Opens the web interface in the browser, logged in as `http.local_user` through a one-time link ([The web interface](#database-web)). Available while the server runs. |
| **Start server** | Starts the server. Available while it is stopped, crashed or failed to start. |
| **Stop server** | Stops the server cleanly. When clients are connected it asks first (below). |
| **Restart server** | Stops the server and starts it again. |
| **Back up now** | Makes a restore point; notifications tell when it started and when it finished or failed ([Backup and restore](#database-backup)). |
| **Sessions…** | Opens the web interface's [Sessions](#database-web-sessions) page. |
| **Copy connection settings** | Copies `server@host:port` (for example `VizDbServer@studio-db:19396`): what a client needs to connect. |
| **Start at login** | Starts the tray with the desktop session (Linux: `~/.config/autostart/obc-db-tray.desktop`; Windows: the value *OBC Database Tray* of the user's *Run* key). Not shown on macOS: add the tray to *Login Items* in System Settings. |
| **Start server with the tray** | Starts the server whenever the tray starts. Shown in child-process mode only; a service starts by itself. |
| **Settings…** | Opens the [Settings](#database-web-settings) page. |
| **Show log…** | Opens the [Log](#database-web-log) page; while the server is stopped, the folder of the log file. |
| **Open data folder** | Opens the [data folder](#database-data) in the file manager. |
| **OBC Manual** (F1) | Opens this chapter. **Manual (PDF)** opens the PDF manual when it is installed. |
| **About** | The version of the tray. |
| **Quit tray** | Quits the tray. The server keeps running. |

The icon shows the state:

![The icons of the tray](images/database-tray-icons.png){width=90%}

| State | Meaning |
|---|---|
| Running | The server answers and serves clients. The tooltip shows the sessions and the free disk space. |
| Read-only | The free disk space is below `storage.min_free_mb`: clients can read, saves are refused. It ends by itself when space is freed. |
| Degraded | The server runs but is not fully working, for example a client port is not open. The menu's first line says why. |
| Starting, stopping | An action is under way (the icon blinks). A start that is not ready in 30 seconds counts as failed. |
| Stopped | No server runs on the data folder. |
| Crashed, start failed | The server ended without a clean stop, or could not start. The notification shows the last error lines of its log. |

**Notifications** tell when the server started, stopped without the tray, crashed, could
not start, became read-only or writable again, or degraded, and about backups.

**Stop server** with clients connected asks first:

![Stopping a server that has clients](images/database-tray-stop.png){width=50%}

**Command line.** `obc-db-tray --help` lists the options:

| Option | Meaning |
|---|---|
| `--data-dir <folder>` | The data folder of the server (default `OBC_DB_DATA`, else the platform default). |
| `--obc-db <path>` | The `obc-db` program (default: the one next to the tray, else the one on the `PATH`). |
| `--mode <mode>` | `auto` (default: the service when one is installed for this folder, else a child process), `direct` (always a child process), `systemd` (the user service) or `service` (the Windows service). |
| `--systemctl <path>` | The `systemctl` program to use. |
| `--show` | Started from the menu: opens the web interface when a tray already runs, and offers to create a missing database. |
| `--idle-interval <ms>` | How often the tray asks the server for its state (default 5000; once a second while an action is under way or the menu is open). |
| `--headless` | No icon: states, notifications and addresses are printed instead (automation, tests). |
| `--commands-from-stdin` | Reads menu commands from the standard input (`start`, `stop`, `restart`, `open-web`, `backup`, `copy`, `autostart on`, `quit` and others; automation, tests). |
| `--doc-shots <folder>` | Saves the pictures of this chapter into the folder and quits (used to make the manual). |
| `--version`, `--help` | The version, the options. |

The tray keeps its own setting (**Start server with the tray**) in
`~/.config/obc-db-tray.conf`, and the first error lines of a server it starts in
`~/.cache/obc-db-tray/serve-stderr.log`.

## The web interface {#database-web}

The server serves its web interface on `http://127.0.0.1:19399`, reachable from the same
computer only. To manage the database from other computers set `http.listen` to their
network (or `0.0.0.0`) and, better, `http.tls_cert` and `http.tls_key` so that it is
served over HTTPS only ([Configuration](#database-config)). The web interface is off with
`serve --no-http`.

**Logging in.** **Open web interface** in the tray and `obc-db web-link` open it already
logged in as `http.local_user` (Admin). Otherwise log in with a database user and password:
the same account as in OBC Editor.

![The login page](images/database-web-login.png){width=35%}

Too many failed logins make the page wait a moment. A login lasts `http.session_hours`
(12) hours or until **Log out**. Every user can log in; pages that change the server or
other users' data are for administrators, and the others show a note instead.

![The Dashboard](images/database-web-dashboard.png){width=100%}

The **top bar** and the **side bar** are on every page:

| Item | Meaning |
|---|---|
| **OBC Database** and the server name | The server this page belongs to. |
| The status dot | Green: the server works; yellow: degraded; red: no connection to the server. The tooltip shows the state and the sessions. |
| **Read-only: low disk space** | Shown while the server is [read-only](#database-maintenance). |
| **Not encrypted** | Shown when the web interface can be reached from other computers without HTTPS: passwords travel in plain text. |
| *user* (administrator) | Who is logged in. |
| **Help** | Opens this manual at the page shown. Present when the manual is installed with the server. |
| **Change password** | Changes your own password: the current one, the new one twice. |
| **Log out** | Ends the web session. |
| The side bar | The pages below. |

The pages update themselves while they are open: new sessions, changed files, journal rows
and job progress appear without reloading.

### Dashboard {#database-web-dashboard}

The state of the server at a glance (picture above). Each card:

| Card | Meaning |
|---|---|
| **Services** | **State** (`ok`, `degraded`, `starting`, `stopping`); **Naming service** and **Database server**: running or down, with their ports and addresses; **Web interface**: its port and addresses, (HTTPS) when encrypted; **Connection**: the connection settings clients need (`server@host:port`). The card turns red when a client port is down. |
| **Instance** | **Version**, the **Instance** id, the **Data directory**, when it **Started**, the **Uptime** and the **Storage format**. |
| **Activity** | The number of sessions; **Renderers / editors** and **OBC / other**: sessions by kind of client; **Orphaned**: sessions whose connection was lost and that keep their locks for a while; **Open files** (and how many are being written); **Locks / check-outs**; **Requests**: now, the peak and the average per second. |
| **Storage** | **Free** disk space, **Read-only below** (`storage.min_free_mb`), the **State** (writable or read-only), the server's **Process memory**, the **Journal level**, and a bar of the reserve against the free space. |
| **Content** | **Projects / folders**, **Files** (and their size), **Revisions kept** (older contents kept for **History**), and **By type**: files and size per object type. |
| **Backup** | The **Last restore point** and its result, the number of **Restore points**, the **Schedule** and the **Next** scheduled backup, and the files in the **Trash**. **Back up now** and **Restore points** (administrators). |
| **Actions** | **Copy connection settings**, **Open log**; for administrators **Restart** and **Stop server**, which list the connected sessions and ask first. |
| **Warning** | Shown on top when the server has something to report, for example unknown keys in its configuration file. |

### Browse {#database-web-browse}

The folders and files of the database: the folder tree on the left, the content of the
chosen folder in the middle, the properties of the chosen file or folder on the right.

![Browse: a folder and a scene's properties](images/database-web-browse.png){width=100%}

The **tree** shows projects (the folders directly below the root) and folders with the
number of files in each; ▸ opens a folder's sub-folders, a click shows its content.

The **toolbar** of the middle pane:

| Control | Meaning |
|---|---|
| The folder name | The folder shown. |
| **Filter by name** | Shows only the entries whose name contains the text. |
| **Grid** / **List** | Switches between the table and tiles with thumbnails (below). |
| **New folder** | Creates a folder here. Disabled without write access to the folder. |
| **New project** | At the root only: creates a project. |
| **Export…** | Administrators: exports the chosen file, or this folder, to an archive (the [export dialog](#database-web-import)). |
| **Import here…** | Administrators: opens [Import / Export](#database-web-import) with this folder as the target. |
| The type chips | One per object type in the folder (`SCENE`, `IMAGE`, …): a click shows only that type; several can be on. |

The **list** has the columns **Name** (with badges: *locked by*, *checked out by*, the number
of *links*), **Type**, **Size** (files) or the number of items (folders), **Modified**, **By**
(who saved last), **Owner** and **Access** (`rw rw r-`: read and write for the owner, the
group and the world). A click on a column title sorts by it, a second click reverses the
order; a click on a row chooses it, a double click opens a folder.

![Browse in the grid view](images/database-web-browse-grid.png){width=100%}

The **properties** pane has the actions for the chosen entry; actions you have no right to
are disabled (their tooltip says *Insufficient access rights*):

| Action | Meaning |
|---|---|
| **Rename** | A new name. For a file it renames the link in this folder. |
| **Duplicate** | A copy of the file in the same folder, under a new name (`<name>_copy` is offered). |
| **Link to…** | Links the file into another folder too (one file, several folders; changing it changes it everywhere). The folder is given by its path, such as `/News/Lower_Thirds`. |
| **Move to…** | Moves the file's link, or the folder, to another folder. |
| **Check out** / **Check in** | Reserves the file for you so that others cannot save it, and releases it again ([check out in the editor](#editor-asset-checkout)). |
| **Unlock** | Removes the lock a client holds on the file. It asks first: the client that held it may lose its edit lock. Who may unlock is set by `server.unlock_policy`. |
| **Owner…** | Gives the file or folder to another user; for a folder optionally with everything below it. Only the owner and administrators. |
| **Access…** | The access mask (below); for a folder optionally for everything below it. Only the owner and administrators. |
| **Download** | Downloads the file's content as a `.vdb` file. |
| **Delete…** | Deletes (below). |

![The Set access dialog](images/database-web-access.png){width=60%}

**Set access** has a read and a write box for **User** (the owner), **Group** (users in the
owner's group) and **World** (everybody else), and the **raw** mask in hexadecimal; both
change together ([Users, groups and rights](#database-users)). Nodes that are not yours
are skipped when the change goes down a folder.

**Delete…** of a file asks **What**:

| Choice | Meaning |
|---|---|
| **Only the link in this folder** | The file stays in its other folders. Offered first when it has several. |
| **The file (all its links)** | The file goes to the trash ([Maintenance](#database-maintenance)). |
| **The file and references only it uses** | Also the files it uses that nothing else uses (the images and fonts of a scene, for example). |
| **Force delete (administrator)** | Deletes even when the file is locked or used by other files. |

**Show plan** lists the steps first; **Delete** runs them, or the plan names the problems
(a file in use, a lock) and nothing is deleted. **Delete…** of a folder lists everything
below it and deletes the folder with its content after a confirmation; files that are
linked elsewhere too keep those links.

The properties have tabs:

| Tab | Meaning |
|---|---|
| **General** | Name, link name, type, id (**Copy** puts it on the clipboard), path, owner, access, created, modified (and by whom), size, checksum, who checked it out or locks it, the revision, the folders it is linked into, when it expires, and **Your rights** on it; a thumbnail when the file has one. A folder shows its sub-folders and files. |
| **Keywords** | The keywords of the file: a click on a keyword assigns or removes it (at most 20), **Add** creates a new keyword and assigns it, **Save** stores the choice. |
| **References** | **Uses**: the files this file refers to (missing ones in red); **Used by**: the files that refer to it. A click selects the file in its folder. |
| **Units** | The parts the file's content consists of, with size and fragments, and its version text. |
| **History** | The revisions kept (`revisions.keep`, `revisions.keep_days`): when, by whom, with which program, how big. **Restore** makes an old revision the current content, as a new revision. |
| **Add-ons** | Extra data clients store with the node, as XML. Administrators can edit and **Save** it. |

### Search {#database-web-search}

![Search](images/database-web-search.png){width=100%}

| Control | Meaning |
|---|---|
| The search text | Words that must all match a file: its name, folder, owner, id, type, keywords or dates. `-word` excludes; `*`, `?` and `[a-z]` are wildcards; `<id>` or `{id}` (or a pasted id) finds a file by the beginning of its id. Enter searches. |
| **All types** | Only files of one object type. |
| **folder path (optional)** | Only files in this folder and below. |
| **modified** … **to** | Only files modified between these dates. |
| **Search** | Searches; at most 500 results. A click on a result shows it in [Browse](#database-web-browse). |

### Sessions {#database-web-sessions}

![Sessions](images/database-web-sessions.png){width=100%}

Every client logged in to the database:

| Column | Meaning |
|---|---|
| **Session** | The session id. |
| **User** | Who is logged in. |
| **Host** | The client's computer and network address. |
| **Module** | The program and its kind: `engine` (a renderer), `gui` (an editor), `obc` (another OBC program), `terminal`, `other`. |
| **Flags** | The session's flags as the client sent them. |
| **Login**, **Last activity** | When it logged in and when it last asked something. |
| **Open** | Files it has open. |
| **Locks** | The files it locks (a click lists them). |
| **State** | `connected`, or `orphaned` with the seconds left: the connection is gone and the session keeps its locks for `server.orphan_timeout` seconds in case the client comes back. |
| **Filter** | The kinds of change notices the client asked for. |

Administrators have more:

| Control | Meaning |
|---|---|
| **Send message…** | Sends a text to **Everybody**, to one user or to one group; clients that show messages show it. |
| **Limit** and **Session limit…** | **No limit**; **At most N sessions**; **No new logins**; **No new logins except administrators**. The limit lasts until the server restarts (for a lasting limit set `server.max_sessions`). |
| **Disconnect** | Closes the session's connection; it becomes orphaned and keeps its locks until the orphan timeout. |
| **End** | Ends the session now and releases its locks (listed first). The client may lose its edit lock. |

### Users & Groups {#database-web-users}

![Users & Groups](images/database-web-users.png){width=100%}

The **Users** table: **Id**, **Nick name** (the login name), **Full name**, **Group**,
**Status** (active or disabled, *must set password*), **Write rights U/G/W** (the user's
rights mask), **Last login** (when and from where) and the number of **Sessions**.
Administrators have **New user…**, **Edit** and **Delete** (not for Admin); other users can
edit their own full name.

![Editing a user](images/database-web-user-edit.png){width=45%}

| Field | Meaning |
|---|---|
| **Id (empty = next free)** | New users: the id, normally left empty. |
| **Nick name** | The login name. |
| **Full name** | The name shown to people. |
| **Group** | The user's group. |
| **Active** | Off: the user cannot log in. |
| **Rights** | The user's rights mask ([Users, groups and rights](#database-users)). |
| **Use the group defaults** | Takes the group's default rights instead. |
| **Password** / **New password (empty = keep)** | Sets the password; empty keeps it (or, for a new user, leaves it unset). |
| **Must set a new password** | The user has to set a new password before the next login. |
| **Delete stored user settings** | Deletes the settings that clients stored for this user in the database. |

**Delete** asks first; a user who owns folders or files is asked for the **New owner** of
them. Running sessions of a deleted user keep running until they log off.

The **Groups** card: **Id**, **Name**, **Status**, **Default rights** (the mask new members
and new folders get) and **Members**. **New group…** and **Edit** (name, active, default
rights, **Add member (user id)**); **Delete** is for empty groups. Administrator and Guest
cannot be deleted.

**Effective rights** answers *why can or can't a user save here?*: choose a user (only
yourself unless you are an administrator), type a folder or file path and **Check**. It shows
the user's class for that node (owner, group or world), whether the user may **Read**,
**Write** and **Create inside**, whether the user is the owner or an administrator, and the
reasons. **How rights work** below sums up the rules.

### Keywords {#database-web-keywords}

![Keywords](images/database-web-keywords.png){width=100%}

**Keywords** lists every keyword with the number of **Files** that have it. **Add** creates
one; **Files** lists the files with it; administrators can **Rename** and **Delete** (a used
keyword is removed from its files after a question). Files get their keywords on the
**Keywords** tab of [Browse](#database-web-browse), in OBC Editor, or from other clients.

**Object types** lists the types of objects the database knows (`SCENE`, `IMAGE`, `FONT`,
…) with the number of files and their size. **Add type…** (administrators) adds a type with
an id and an upper-case name, for clients that store types of their own.

### Journal {#database-web-journal}

![Journal](images/database-web-journal.png){width=100%}

The journal records what changed in the database and who changed it: files saved, renamed,
moved, deleted, users and groups changed, backups, starts and stops. How much it records is
`journal.level`.

| Control | Meaning |
|---|---|
| **All levels** | Only `info`, `warning` or `error` rows. |
| **contains**, **does not contain** | Only rows whose text contains, or does not contain, the words. |
| **from**, **to** | Only rows between these dates. |
| **Filter** | Applies the filter; 200 rows at a time, **More…** loads the next 200. |
| **live** | New rows appear while the page is open. |
| **Export JSONL**, **Export CSV** | Downloads the filtered rows. |
| **Delete filtered…** | Administrators: deletes the rows matching the filter, or the whole journal when no filter is set (after a question). |

The columns are **Date**, **Level**, **Application** (the program that made the change),
**Object** (the file or folder) and **Text**.

### Log {#database-web-log}

![Log](images/database-web-log.png){width=100%}

The end of the server's [log file](#database-logs), for administrators:

| Control | Meaning |
|---|---|
| The level (`DEBUG`, `INFO`, `WARN`, `ERROR`) | The lowest level shown. The server writes only what `log.level` lets through. |
| The number of lines (200, 500, 2000, 10000) | How much of the end of the log is shown. |
| **follow** | Reloads every 3 seconds and stays at the end. |
| **Refresh** | Reloads now. |
| **Download:** | The log file and its rotated copies, one button each. |

### Backup {#database-web-backup}

![Backup](images/database-web-backup.png){width=100%}

For administrators ([Backup and restore](#database-backup)):

| Control | Meaning |
|---|---|
| **Back up now** | Makes a restore point; the progress shows above the list. |
| **Restore points** | Every restore point: its name, **Time**, **Files**, **Content files**, **Size** and **Result**. |
| **Restore to new directory…** | Builds a new data folder from the restore point (an absolute path to a folder that does not exist yet or is empty), checks it and shows how to start it. The running database is not touched. |
| **Schedule** | `off`, `hourly`, `daily HH:MM` or `weekly <day> HH:MM` (days `mon` … `sun`), in the server's local time. |
| **Keep restore points** | How many restore points are kept; older ones are removed after each backup. |
| **Directory** | Where the restore points go: relative to the data folder or absolute. *Directory now* shows the full path. |
| **After a backup run** | A program run after each backup with the restore point's folder as its argument, for example a script that copies it to another disk. |
| **Back up when the server stops** | Makes a restore point at every clean stop. |
| **Save** | Stores these settings (the `[backup]` keys of the configuration file); they take effect at once. |

### Import / Export {#database-web-import}

![Import / Export](images/database-web-import.png){width=100%}

For administrators ([Importing and exporting](#database-import-export)). Each import or export
runs as a **job**: its progress, messages and a **Cancel** button appear on top of the page,
and **Recent jobs** lists the jobs since the server started, with **Download** for finished
exports.

| Card | Meaning |
|---|---|
| **Import an archive (.via)** | **Archive**: the file to upload; **Target folder**; **Structure**: *rebuild the original structure*, *original structure below the target* (default) or *everything into the target folder*; **Existing files**: *overwrite existing files*, *skip existing files* or *import as duplicates*; **Keep owner / dates / access**: take the owners, dates and access masks from the archive (owners are matched by nick name) or make them yours and now. **Import** starts. |
| **Import .vdb files** | **Files**: one or more `.vdb` files; **Target folder**. **Import** imports them one after the other. |
| **Import from another Graphic Hub** | Copies from another running database: **Naming host**, **Naming port** (19396), **Server name**, **User** and **Password** on the source, **Source folder** and **Target folder here**; **Also**: *users and groups*, *keywords*, *user settings*, *add-ons*; **Run**: *dry run (count only)* (on by default) and *resume* (skip the folders a previous run finished). **Start** starts. Only read requests go to the source; nothing there is locked or changed. The password is used for this login and not stored; imported users must get a new password. |
| **Export** | **Folders or files (comma separated paths)**, then **Export…**: **Format** (*.via archive* or *.vdb files + tree.json (tar)*), **With the files they use**, **All folder links**. The archive is downloaded from the job when it is ready. |

### Maintenance {#database-web-maintenance}

![Maintenance](images/database-web-maintenance.png){width=100%}

| Card | Meaning |
|---|---|
| **Integrity check** | **Check** verifies the folder tree, links, every revision's content and checksum, the unit tables, keywords and leftovers, and lists problems and warnings (warnings are legal states such as a reference to a missing file). **Check and fix** also removes leftovers and rebuilds derived data, never content; saves wait while it runs. **Prune old revisions now** removes revisions beyond `revisions.keep` / `revisions.keep_days` at once instead of at the next save. Administrators. |
| **Trash** | Deleted files, kept for `storage.keep_deleted_days` days: **Name**, **Type**, **Was in** (the folders it was linked into; *folder gone* when one no longer exists), **Deleted**, **By**, **Purged after** and **Size**. **Restore** puts a file back into its folders (or a folder you name); **Purge** deletes one for good; **Empty the trash** all. Administrators. |
| **Replace references** | Makes every file that uses one file use another one of the same type instead: **Used file** and **Replacement (same type)** as paths or ids, **Preview** lists the files that would change, **Replace in *n* file(s)** changes them (each gets a new revision). |
| **Duplicates (same content)** | Files whose content is identical, grouped, with links to them. |
| **Expired files** | Files whose expiry date has passed. |

### Settings {#database-web-settings}

![Settings](images/database-web-settings.png){width=100%}

Every key of the [configuration file](#database-config), by section, for administrators:
the key, its value (a list for yes/no and choices) and what it does; **(restart)** marks the
keys that take effect only after a restart. The page shows the file's values, not
`serve` options that override them. **Save** writes the changed keys into `obc-db.conf`
(comments and unknown keys are kept, a wrong value is refused) and, when a restart is
needed, offers **Restart now**. Unknown keys found in the file are listed under the
sections.

### About {#database-web-about}

![About](images/database-web-about.png){width=100%}

The product, **Version**, **Part of** (Integra OBC), the **Protocol** it speaks, **Build**,
**Compiler**, **Qt**, **SQLite** and **System**; the **Third-party components**; and **Your API
tokens**: tokens let scripts use the [HTTP API](#database-api) as you. **New API token…** asks
for a **Label** and **Expires after days (0 = never)** and shows the token once (copy it
then); **Revoke** ends one.

## Users, groups and rights {#database-users}

Every **user** belongs to one **group** and has a **rights mask**; every folder and file has
an **owner** and an **access mask**. Both masks have a read and a write bit for three
classes: **User** (the owner), **Group** (users in the owner's group) and **World**
(everybody else).

| Mask | Bits | Meaning |
|---|---|---|
| User | `0x0001` read, `0x0002` write | The owner. |
| Group | `0x0010` read, `0x0020` write | Members of the owner's group. |
| World | `0x0100` read, `0x0200` write | Everybody else. |

So `0x0133` (shown as `rw rw r-`) is read and write for the owner and the group, read for
the others: the default rights of a new group. The web pages show the masks as `rw rw r-`
next to the number.

| Rule | Meaning |
|---|---|
| Reading | Needs the node's read bit for the user's class. |
| Writing | Needs the node's write bit for the user's class **and** the write bit for that class in the user's own rights. |
| Creating inside a folder | Needs the user's own User-write right and write access to the folder. New folders get the creator's group mask; new files the mask the client asks for, limited by the group mask (`server.apply_group_defaults`). |
| Administrators | Members of group 1 (**Administrator**) can do everything. |
| Locks | A file open for editing in a client is locked. `server.unlock_policy` says who may remove another session's lock: `same-user` (administrators and the same user from another session; default), `holder-only` (administrators only), `gh` (anybody, as the original server). |

OBC Editor, OBC Renderer and the other clients see and enforce exactly these rights: a
refused save shows the access-rights message. Users and groups are managed on the [Users
& Groups](#database-web-users) page or with `obc-db user` and `obc-db group`:

```
obc-db group add Graphics --rights 0x0133
obc-db user add operator --group Graphics --full-name "Graphics Operator"
obc-db user passwd operator
obc-db user disable operator
obc-db user delete operator --new-owner 1
```

`user add` and `user passwd` ask for the password unless `--password-fd` or `--no-password`
is given. `server.allow_empty_passwords` allows users without a password to log in (off by default);
`server.hide_user_list` hides the user list that clients offer at their login.

## Importing and exporting {#database-import-export}

| Format | Meaning |
|---|---|
| `.via` archive | One file with folders, files, their references, owners, keywords and dates: the archive format of OBC Editor ([Archives](#editor-archive)) and of the Graphic Hub family. |
| `.vdb` files | One file per object, as clients and other tools write them. An export also writes `tree.json` with the folders and names. |
| Another database | A running Graphic Hub or OBC Database, copied over the network. |

Imports and exports run on the [Import / Export](#database-web-import) page, in OBC Editor,
or from the command line:

```
obc-db import-via news.via --to /News --mode under-target --overwrite skip
obc-db import-vdb ~/exported/ --to /Imported
obc-db export-via --from /News --from /Demo/simple_vs --to news.via --with-references
obc-db export-vdb --from /News --to ~/news-export
obc-db import-hub --host old-hub --user Admin --from /Shows --to /Shows --dry-run
```

**Structure** of an archive import (`--mode`):

| Mode | Meaning |
|---|---|
| `rebuild` | Rebuilds the archive's folders from the root, as they were (the command line's default). |
| `under-target` | Rebuilds them below the target folder (the web page's default). |
| `target-only` | Puts every file into the target folder, without sub-folders. |

**Existing files** (`--overwrite`): `overwrite` replaces a file that has the same id (the
old content stays as a revision), `skip` keeps it, `duplicate` imports a copy with a new id.
Owners in an archive are matched by nick name; missing ones are created without a password.

**`obc-db import-hub`** copies from another server and changes nothing there:

| Option | Meaning |
|---|---|
| `--host <host>` | The source's naming host (required). |
| `--port <port>` | Its naming port (default 19396). |
| `--server <name>` | Its server name (default `VizDbServer`). |
| `--user <nick>` | The user to log in with (default Admin). |
| `--password-fd <fd>` | Reads that user's password from a file descriptor (else a prompt). |
| `--from <path>`, `--to <path>` | The source folder (default `/`, everything) and the target folder here (default `/`). |
| `--users` | Also users and groups; they must get new passwords here. |
| `--keywords` | Also the keywords and the files' keywords. |
| `--settings` | Also the user settings clients stored. |
| `--addons` | Also the add-on data of folders and files. |
| `--dry-run` | Counts what would be imported, changes nothing. |
| `--resume` | Skips the folders a previous run finished. |
| `--rate <n>` | At most *n* files per second, to spare the source (default unlimited). |
| `--data-dir <folder>` | The data folder to import into. |

## Backup and restore {#database-backup}

A **restore point** is a consistent copy of the metadata, taken while the server runs, with
the content files it needs. Content is shared between restore points: a backup copies only
content that is new since the last one, so frequent backups are cheap. Restore points are
named by their time (`20261219-020923`, UTC) and kept in `backup.dir` (`backups/` in the
data folder; another disk is better).

| Way | Meaning |
|---|---|
| **Back up now** | In the tray, on the Dashboard and on the [Backup](#database-web-backup) page. |
| `obc-db backup [--to <folder>]` | From the command line (through the running server, or directly on a stopped data folder). |
| `backup.schedule` | `hourly`, `daily 03:00`, `weekly sun 02:00`, or `off` (default). |
| `backup.on_shutdown` | A restore point at every clean stop. |

After each backup the oldest restore points beyond `backup.keep` (7) are removed, and the
program of `backup.command` runs with the new restore point's folder as its argument.
`obc-db backups` lists the restore points.

**Restoring** never replaces the running database: it builds a new data folder, checks it
and gives it a new instance id.

```
obc-db backups
obc-db restore 20261219-020923 --to /srv/obc-db-restored
obc-db serve --data-dir /srv/obc-db-restored \
    --naming-port 29396 --server-port 29397 --http-port 29399
```

Start the restored folder on other ports to look at it next to the running database, or
stop the old server and start the restored one in its place (with the usual ports, or by
pointing the service's `OBC_DB_DATA` to it).

## Maintenance: trash, check {#database-maintenance}

**Revisions.** Saving a file keeps its previous content as a revision: `revisions.keep`
(3) revisions and those of the last `revisions.keep_days` (30) days, whichever keeps
more. The **History** tab of [Browse](#database-web-browse) restores one.

**Trash.** A deleted file stays in the trash for `storage.keep_deleted_days` (7) days; 0
deletes at once, as the original server does. The trash is on the [Maintenance](#database-web-maintenance)
page and on the command line:

```
obc-db trash list
obc-db trash restore 37ECAD4B-C345-4187-A331-ADB64594A4E6 --folder /Demo
obc-db trash purge --older-than-days 3
```

**Check.** `obc-db check` (or **Check** on the Maintenance page) verifies the whole
database; `obc-db check --fix` removes leftovers (for example content no file uses any more)
and rebuilds derived data, never content. Run it after a crash or a disk problem; it ends
with exit code 10 when it finds problems.

**Disk space.** When the free space of the data folder's disk falls below
`storage.min_free_mb` (1000 MB) the server becomes **read-only**: clients can open files but
not save them, the tray icon and the web banner say so. It becomes writable again by itself
once space is free.

## Clients: OBC Editor, OBC Renderer, OBC Control and others {#database-clients}

A client needs four things to connect, which **Copy connection settings** puts together as
`server@host:port`:

| Setting | Meaning |
|---|---|
| Host | The computer that runs the database. |
| Naming port | 19396 (`server.naming_port`). The client asks the naming service there for the server. |
| Server name | `VizDbServer` (`server.name`). |
| User and password | A database user ([Users, groups and rights](#database-users)). |

| Client | Where it is set |
|---|---|
| OBC Editor | The [login window](#editor-login) and the [Database](#editor-config-database) page of its Configuration. It passes the login to the renderer it starts. |
| OBC Renderer | The `[hub]` section of its [configuration file](#renderer-config) or `--hub user@host:port/server`; the password from `hub.passwordFile` or `OBC_GH_PASSWORD`. |
| OBC Control | Its project's database login ([OBC Control](#control)). |
| Other clients | Clients of the Graphic Hub family connect with the same host, naming port, server name and user. They see the same folders, rights, locks and check-outs. |

After the naming port, clients talk to the server port 19397 (`server.server_port`); both
must be open in a firewall between client and server. When clients reach the server
through an address it does not know as its own (a NAT, another name), put that address
into `server.advertise`. The server checks each client every `server.ping_interval` (61)
seconds; a client that disappears leaves an **orphaned** session that keeps its locks for
`server.orphan_timeout` (180) seconds.

## Running as a service {#database-service}

**Linux.** `obc-db service install` writes a systemd unit and enables it:

```
obc-db service install --start              # a user service for this user's database
obc-db service install --start --linger     # … that starts at boot, without a login
systemctl --user status obc-db              # or: obc-db service status
journalctl --user -u obc-db                 # its messages
obc-db service uninstall
```

The user service runs `obc-db serve --foreground` with the data folder of `--data-dir` (or
`OBC_DB_DATA`, else the default), restarts it when it fails and stops it within 30 seconds.
The tray then starts and stops the server through the service. A **system service**
(`--system`, as root) runs as the user `obc-db` with the data folder `/var/lib/obc-db`;
create that account and the database first, as `obc-db service install --system` explains.
`--dry-run` shows the unit without writing it.

**Windows.** The installer offers the **OBC Database** service
([installation](#installation-windows-service)); from an elevated prompt:

```
obc-db service install --start
obc-db service status
obc-db service uninstall
```

The service starts with Windows, runs as *Local Service* with the data folder
`%ProgramData%\OBC\db`, and opens the naming and server ports (and the web port, when it is
not limited to this computer) in the Windows firewall unless `--no-firewall` is given. The
data folder and the control channel are open to the system, administrators, the service and
the user who installed it. `sc start obc-db` and `sc stop obc-db` work too; the log is in the
data folder's `logs` folder. Uninstalling keeps the data folder.

**macOS.** There is no service installer: start the server with the tray (**Start server
with the tray** and the tray in *Login Items*) or with `obc-db serve` from a script.

## Configuration file and ports {#database-config}

`obc-db.conf` in the data folder holds the server's settings. `init` writes it with every
key at its default and a comment; an empty or missing file is valid. It never holds
passwords. Change it on the [Settings](#database-web-settings) page, with
`obc-db config set section.key value`, or in a text editor while the server is stopped.
Keys marked *restart* take effect at the next start; the others at once. Unknown keys are
kept and reported (Dashboard, log).

```
[server]
name = VizDbServer
listen = 0.0.0.0
naming_port = 19396

[http]
listen = 127.0.0.1
port = 19399
```

**Ports**

| Port | Key | Meaning |
|---|---|---|
| 19396 | `server.naming_port` | The naming service: clients look up the server here. |
| 19397 | `server.server_port` | The database server: clients' requests. |
| 19399 | `http.port` | The web interface, the HTTP API and `/health`; this computer only by default. |

**[server]**

| Key | Default | Restart | Meaning |
|----------------------------------------|-------------|------|-------------------------------------|
| `server.name` | `VizDbServer` | yes | The server name clients look up in the naming service. |
| `server.listen` | `0.0.0.0` | yes | The addresses of the naming and server ports (comma list; `0.0.0.0` = every network, `127.0.0.1` = this computer only). |
| `server.naming_port` | `19396` | yes | The naming service port. |
| `server.server_port` | `19397` | yes | The database server port. |
| `server.advertise` | (empty) | yes | The addresses the server gives clients to connect to; empty: its own addresses. Needed behind NAT or when clients know the server by another name. |
| `server.workers` | `0` | yes | Threads that answer requests (0 = one per processor core). |
| `server.max_sessions` | `0` | yes | The most sessions at a time (0 = no limit). |
| `server.orphan_timeout` | `180` | yes | Seconds an orphaned session (its client gone) keeps its locks. |
| `server.ping_interval` | `61` | yes | Seconds between checks that a client is still there. |
| `server.shutdown_grace` | `10` | no | Seconds a stop waits for saves under way. |
| `server.allow_empty_passwords` | `false` | yes | Lets users without a password log in. |
| `server.hide_user_list` | `false` | yes | Hides the user list clients offer before the login. |
| `server.allow_remote_shutdown` | `false` | yes | Lets a client shut the server down with a protocol request. |
| `server.unlock_policy` | `same-user` | yes | Who may remove another session's lock: `same-user`, `holder-only` or `gh` ([rights](#database-users)). |
| `server.apply_group_defaults` | `true` | yes | New files get at most their creator's group default mask. |

**[http]**

| Key | Default | Restart | Meaning |
|----------------------------------------|-------------|------|-------------------------------------|
| `http.listen` | `127.0.0.1` | yes | The addresses of the web interface (comma list; `0.0.0.0` = every network). |
| `http.port` | `19399` | yes | The web interface's port. |
| `http.tls_cert` | (empty) | yes | A PEM certificate file. With `http.tls_key` the web interface is served over HTTPS only. |
| `http.tls_key` | (empty) | yes | The PEM private key of that certificate. |
| `http.session_hours` | `12` | yes | How long a web login lasts. |
| `http.cors_origins` | (empty) | yes | Other web origins whose pages may call the HTTP API (comma list). |
| `http.local_user` | `Admin` | yes | The user the one-time local login link (tray, `web-link`) logs in as. |

**[storage]**, **[revisions]**

| Key | Default | Restart | Meaning |
|----------------------------------------|-------------|------|-------------------------------------|
| `storage.blob_dir` | `blobs` | yes | The folder of the content files (relative to the data folder or absolute). |
| `storage.min_free_mb` | `1000` | no | Below this much free disk space (MB) the server is read-only. |
| `storage.keep_deleted_days` | `7` | yes | Days deleted files stay in the trash (0 = no trash). |
| `revisions.keep` | `3` | yes | Previous revisions kept per file. |
| `revisions.keep_days` | `30` | yes | Revisions of this many days are kept too, whichever keeps more. |

**[backup]**

| Key | Default | Restart | Meaning |
|----------------------------------------|-------------|------|-------------------------------------|
| `backup.dir` | `backups` | no | The folder of the restore points (relative to the data folder or absolute). |
| `backup.schedule` | `off` | no | `off`, `hourly`, `daily HH:MM` or `weekly <day> HH:MM`. |
| `backup.keep` | `7` | no | Restore points kept. |
| `backup.on_shutdown` | `false` | no | A restore point at every clean stop. |
| `backup.command` | (empty) | no | A program run after each backup with the restore point's folder as its argument. |

**[journal]**, **[log]**, **[control]**

| Key | Default | Restart | Meaning |
|----------------------------------------|-------------|------|-------------------------------------|
| `journal.level` | `changes` | yes | What the journal records: `off`, `errors`, `warnings`, `changes` (every change; also failed logins and the administrators' interventions, as warnings) or `all` (everything the server journals). |
| `log.level` | `info` | yes | What the log records: `error`, `warning`, `info`, `debug` or `trace` (`debug` with the protocol's raw data). |
| `log.file` | `logs/obc-db.log` | yes | The log file (relative to the data folder or absolute); `-` or `journal`: no file, only the standard error, which a systemd service passes to its journal. |
| `log.max_size_mb` | `20` | yes | The log file is rotated at this size. |
| `log.keep_files` | `5` | yes | Rotated log files kept (`obc-db.log.1` … `.5`). |
| `control.socket` | `run/control.sock` | yes | The control socket the command-line tool and the tray use (Linux, macOS; Windows uses a named pipe). |

**Environment variables**

| Variable | Meaning |
|---|---|
| `OBC_DB_DATA` | The data folder, when `--data-dir` is not given (`obc-db`, `obc-db-tray`, the service). |
| `OBC_DB_ADMIN_PASSWORD` | `init` only: the Admin password, for installers. |
| `OBC_DB_DEMO` | `init` only: `1` adds the demo content, as `--demo`. |

## Logs and the journal {#database-logs}

The **log** (`logs/obc-db.log` in the data folder) has the server's technical messages, one
line each, with the time (UTC), level and area:

```
2026-12-19T02:04:48.479Z INFO  [jobs] job 1-2b74dc (backup) done
```

`log.level` (or `serve --log-level`) sets the detail; at 20 MB (`log.max_size_mb`) the file is
rotated and 5 old files are kept. The same lines go to the terminal or the service's journal.
The [Log](#database-web-log) page shows and downloads it; **Show log…** in the tray opens it.

The **journal** is different: it is kept in the database and records what users and
clients changed, for people rather than for diagnosis ([Journal](#database-web-journal)).

## HTTP API {#database-api}

The web interface is built on a JSON API under `/api/v1/` that scripts can use too: the
status, folders and files (browse, search, download, rename, move, delete), users, groups,
keywords, sessions, the journal, backups, imports, exports and maintenance, each with the
same rights as on the web pages. A script authenticates with an **API token** (made on the
[About](#database-web-about) page) in the header `Authorization: Bearer <token>`:

```
curl -H "Authorization: Bearer $TOKEN" http://127.0.0.1:19399/api/v1/status
curl -H "Authorization: Bearer $TOKEN" "http://127.0.0.1:19399/api/v1/search?q=logo"
```

Two addresses need no login, for monitoring: `/health` (the state as JSON; status 503 when
the server is not working) and `/health/ready` (`{"ready": true}` once the server serves
clients). `obc-db status --url` reads `/health`.

## Troubleshooting {#database-troubleshooting}

| Problem | What to do |
|---|---|
| `obc-db serve` ends with exit code 4 | A port is in use, usually by another server: `obc-db status`, or choose other ports (`--naming-port`, `--server-port`, `--http-port`). |
| Exit code 2, *already used by another server* | A server runs on this data folder already. `obc-db status --data-dir …` shows it. |
| Clients cannot connect from other computers | Both client ports (19396 and 19397) must be open in the firewall; `server.listen` must not be `127.0.0.1`; behind NAT set `server.advertise`. |
| Clients connect but cannot open or save | Saves refused everywhere: the server is read-only (low disk space, see the tray and the Dashboard). For one user: [Effective rights](#database-web-users) shows why. |
| A file stays locked after a client crashed | The orphaned session releases it after `server.orphan_timeout`; an administrator can **End** the session or **Unlock** the file now. |
| The web interface does not open from another computer | It listens on this computer only: set `http.listen` (and preferably HTTPS) and restart. |
| **Open web interface** says the login link is invalid | The link works once, for 60 seconds, from the same computer; `http.local_user` must be an active user. |
| The tray shows *Start failed* | The notification and **Show log…** have the reason; a server it started writes its first errors to `~/.cache/obc-db-tray/serve-stderr.log`. |
| The tray says the desktop has no system tray | Use the web interface (`obc-db web-link`) and `obc-db status`, `stop`, `restart` instead. |
| Forgotten Admin password | On the server's computer, as the owner of the data folder: `obc-db user passwd Admin` (the server may run). |
| A database after a crash or a disk error | `obc-db check`, then `obc-db check --fix`; restore from a restore point when content is damaged. |
