# ZFSMgr: OpenZFS manager for the command line, local and remote

**ZFSMgr** manages **OpenZFS** pools, datasets, snapshots and transfers on **Linux, macOS,
FreeBSD and Windows**, on the machine you are sitting at and on any other you can reach over
SSH, from a command line tool, **`zfsmgr-cli`**, and a graphical interface over it,
**`zfsmgr-gui`**.

## Version 2.0: release candidates

**ZFSMgr 2.0 is published as release candidates (2.0.0rcN).** It is the command line client
(`zfsmgr-cli`), its daemon (`zfsmgr-agent`) and, for the first time since 1.x, a graphical
interface: a Java 21 program that runs `zfsmgr-cli` underneath. The interface is new and may
have bugs; the CLI is the reference.

New in 2.0: one configuration for the whole network, kept by the daemons (`network seed`,
`network join`); FIDO2 security keys that open ZFSMgr besides the master password
(`master-key`); bookmarks; and computers without OpenZFS install as clients of the others.

## Beta notice and legal disclaimer

This software is provided **"AS IS"**. ZFS administration can destroy data: commands that
modify ask for confirmation, but they do what you tell them.

- It may contain defects, regressions, data-loss scenarios, or incomplete behaviours.
- Use it at your own risk, especially on production systems or critical data.
- The author (Eladio Linares) provides **no warranty** and assumes **no liability** for direct
  or indirect damage, data loss, service interruption, or any other consequence of its use.

Legal references: **GNU GPL v3**, Section 15 (*Disclaimer of Warranty*) and Section 16
(*Limitation of Liability*).

## Installing

Download `zfsmgr-<version>.jar` and its `.sha256` from the
[Releases page](https://github.com/Nazari/ZFSMgr/releases) (the current one is 2.0.0rc5).
From a terminal, `curl` avoids the quarantine that macOS browsers attach to downloads:

```sh
curl -LO https://github.com/Nazari/ZFSMgr/releases/download/v2.0.0rc5/zfsmgr-2.0.0rc5.jar
curl -LO https://github.com/Nazari/ZFSMgr/releases/download/v2.0.0rc5/zfsmgr-2.0.0rc5.jar.sha256
sha256sum -c zfsmgr-2.0.0rc5.jar.sha256      # macOS: shasum -a 256 -c …
```

The `.jar` carries the CLI and the daemon for every platform, the graphical interface, and one
installer per system. There are two ways in:

- **With Java 21 or later**, open it (`java -jar zfsmgr-2.0.0rc5.jar`, or a double-click): a
  graphical installer installs on this computer, then shows your network —it creates it or
  joins you to one, and adds machines— and installs or updates ZFSMgr on the machines you
  mark, over SSH.
- **Without Java**, the `.jar` is also a zip: `unzip zfsmgr-2.0.0rc5.jar`, `cd
  zfsmgr-2.0.0rc5` and run the installer of your system:

| System | Installer | Notes |
|---|---|---|
| Linux | `sh install-linux.sh [--with-daemon]` | x86_64 |
| macOS | `sh install-macos.sh [--with-daemon]` | Apple Silicon and Intel |
| FreeBSD | `sh install-freebsd.sh [--with-daemon]` | amd64, experimental (tested on 15.1) |
| Windows | `install-windows.cmd [-WithDaemon]` | x64 |

Each installer checks the package's checksums before touching anything and elevates by itself
(sudo, or Windows' administrator prompt) when it has to. If the machine has OpenZFS it must be
**2.3 or later** (not checked on Windows); without OpenZFS, ZFSMgr installs anyway, as a
**client** for managing other machines, and no daemon is offered. With OpenZFS it offers to
install the local daemon;
`--with-daemon` / `--no-daemon` (`-WithDaemon` / `-NoDaemon` on Windows) answer in advance.
`--cli-only` leaves out the interface, `--dry-run` says what it would do and `--uninstall`
removes it. Every installer has `--help`.

You install the package on **one** machine, the one you will work from. The other machines
get their daemon from there, but only once you have told the CLI about them: see below.

## Getting started

**1. Start the shell.** Run `zfsmgr-cli` with no arguments (or `zfsmgr-gui` for the
interface). If this machine has OpenZFS or a daemon, the first time there is a single
connection, named after this computer; a computer without either starts with none. When it
needs to elevate on this machine it asks for your sudo password.

**2. Add every other machine as a connection.** `install-daemon -a` only reaches the
connections you have created; it does not discover machines on its own. At the root,
`zfsm://`, `create` makes a connection:

```text
zfsm://> create nas --type SSH --host nas.local --user me --sudo
zfsm://> create laptop --type SSH --host laptop.local --user me --key ~/.ssh/id_ed25519
```

- `--sudo` when that user has to elevate there, which it does for ZFS. The password is typed
  in, or comes through `--password-fd`; it is never an argument.
- Passwords are stored encrypted with a **master password**, which the shell asks you to
  choose the first time it has something to encrypt.
- Each machine has to be reachable by SSH with that user and have **OpenZFS 2.3 or later**.
- `authorize-key nas` copies this machine's SSH key to `nas`, so it stops asking for the SSH
  password.
- `probe` says whether a connection works and what is on the other side.

`ls` at `zfsm://` lists the connections, whether they answer and which daemon version each one
runs. `edit` changes a connection and `destroy` removes it.

**3. Install the daemons.** With the connections in place:

```text
zfsm://> install-daemon -a --check      # what it would do on each one, touching nothing
zfsm://> install-daemon -a              # installs or updates the daemon everywhere
```

It installs the daemon where it is missing, updates it where it is older, and updates
`zfsmgr-cli` on the machines that already have one. It is the same command for later updates:
install the new package here, then run `install-daemon -a` again. To put the whole package on
another machine —CLI, interface and daemon, with that machine's own installer— there is
`install-package --package <dir> --on zfsm://nas`.

On macOS the daemon needs **Full Disk Access** to read and write datasets: grant it in System
Settings → Privacy & Security to `/usr/local/libexec/zfsmgr-agent`. The connection list warns
when it is missing.

**4. Optionally, share the configuration.** `zfsmgr-cli network seed` on this computer makes
its configuration the network's, kept by every daemon; `zfsmgr-cli network join` on another
computer adopts it, with the network's master password. From then on every computer sees the
same machines, and a change made on one reaches the rest. Without it, each computer keeps its
own configuration.

**5. Work.** `cd nas/tank` and every command acts there. `help` lists the commands and
`help <command>` explains one.

## A quick tour

`zfsmgr-cli` with no arguments is an **interactive shell** where the current location is a
**`zfsm://` URL**, and every command acts on it:

```text
zfsm://> cd mybox/tank/data
zfsm://mybox/tank/data> ls
zfsm://mybox/tank/data> create @before-upgrade
zfsm://mybox/tank/data> send zfsm://backup/pool/data --from @before-upgrade --wait
zfsm://mybox/tank/data> cp +content/report.pdf zfsm://laptop+path/home/me/
```

A URL names any object on any machine:

| URL | What it names |
|---|---|
| `zfsm://backup` | a machine (a connection) |
| `zfsm://backup/pool/data` | a pool or a dataset |
| `zfsm://backup/pool/data@daily` | a snapshot |
| `zfsm://backup/pool/data#mark` | a bookmark |
| `zfsm://backup/pool/data+content/dir/file` | a file inside a dataset |
| `zfsm://backup+path/etc/hosts` | any path on that machine |
| `zfsm://backup/pool/data+properties` | its properties |

Relative names work as in a file system, and **TAB** completes commands, machines, datasets
and files. URLs accept wildcards and lists (`tank/*`, `tank@auto-*`, `{a,b}`): commands that
read gather one table, and commands that modify show the exact list and ask before acting.
`help patterns` and `help urls` explain both.

The commands, as `help` lists them:

```text
Navigation: cd, pwd, ls, info
Creating and destroying, at any level: create, destroy
Connections: devices, edit, connect, probe, disconnect, refresh, repair-mounts,
             authorize-key, export-trust
Pools: labelclear, status, history, scrub, trim, initialize, clear, flush,
       upgrade, reguid, export, import
Datasets: rename, mount, unmount, promote, get, set, inherit, load-key,
          unload-key, change-key
Snapshots: schedule, overview, schedules, rollback, clone, holds, hold, release,
           diff
Delegated permissions: allow, unallow, accounts
Actions: cp, rsync, breakdown, assemble, todir, fromdir
Transfers between machines: send
Background jobs: jobs, job
Daemon: peers, log, install-daemon, install-package
Shell: format, cls, sessions, master-key, master-password, yes, help, exit
```

`help <command>` gives what it does, its options and examples.

### Some things it does

- **`send`** a snapshot to another dataset on the same or another machine, in full or
  incrementally (`--base @snap`, or `--base #bookmark`; `--level` finds the newest snapshot
  both share), with the native `zfs send` flags; `send -n` only estimates and sends nothing.
  Either end can also be a **file** holding the stream: write a snapshot to
  `zfsm://nas+path/backups/x.zfs`, or receive one with `--from` that file. With
  `--comp gzip|lz4|zstd[:level]` the file is stored compressed; reading one needs nothing, the
  format is recognised by its first bytes. An interrupted receive is detected before sending,
  and you choose to continue it (`--resume`) or start over (`--discard-partial`). The ZFS end
  cannot be on Windows; a file there is fine.
- **Transfers run as daemon jobs**, directly between the two machines: the data never passes
  through yours, they survive closing the shell, and `jobs`/`job` follow them. A job only
  reports `done` once the receiving end confirms it.
- **`cp`** and **`rsync`** copy files and trees between datasets and paths, across machines,
  keeping owner, group, mode and times, and warning about ACLs or extended attributes that
  cannot travel.
- **`schedule`** automatic snapshots with retention, and **level** a dataset against another
  machine, or have the backup machine **pull** copies from the source (`--origin`), all run by
  the daemons themselves.
- **`breakdown`** a directory into child datasets and **`assemble`** them back; **`todir`** and
  **`fromdir`** move content between a dataset and a directory.
- **Pools**: create them (including from devices given as `+path/dev/...`), scrub, trim,
  import with the native flags, look at an exported pool's status, clear old labels.
- **Bookmarks** (`create #name` on a snapshot), **delegated permissions**
  (`allow`/`unallow`), **encryption keys**, **holds**, **diff**, **rollback**, **clone**,
  **promote**; `destroy -n` is a dry run.

## Scripting

The shell reads its commands from standard input, so a script is the same commands you type,
one per line:

```sh
zfsmgr-cli --password-fd 3 --format json -y 3< <(pass show zfsmgr) <<'END'
send zfsm://nas/pool/home --on zfsm://mybox/tank/home@daily --wait
ls zfsm://nas/pool
END
```

- `--on <url>` (or `--from`) acts on a location without moving to it.
- `--format tsv` is for shell scripts —no header, tabs, `-` where there is no value, like
  `zfs list -H`—; `--format json` is for programs.
- `-y` skips the confirmations. Without a terminal, a command that needs confirmation refuses
  instead of guessing.
- In a script, a syntax error or an unknown command stops the session instead of carrying on
  with the next line.
- **Secrets are never arguments or environment variables**, which any user can see in `ps`.
  The master password comes from a descriptor (`--password-fd`) or from the terminal, and so
  do connection passwords (`create … --password-fd 4`) and passphrases (`load-key
  --password-fd 4`).

On the command line itself, outside the shell, there are only `version`, `connections list`,
`network seed`, `network join`, `url parse <url>` and `--help`.

## How it works

Each managed machine runs **`zfsmgr-agent`**, a native daemon: a single binary with no runtime
dependencies, started by systemd, launchd, rc.d or a scheduled task. The CLI talks to it with
**typed requests** over mutual TLS with a pinned certificate, tunnelled through SSH for remote
machines. SSH is the transport, not an interpreter: it carries the tunnel and installs the
daemon. The few exceptions that still run a command over SSH are `holds` (`zfs holds`) and
`fromdir` when the daemon-to-daemon copy is not possible (a `tar` pipeline).

The daemons also talk to each other: transfers, copies, levelling and pulls go from one daemon
to the other, with a per-transfer token, and they keep the network's configuration in step.

The interface runs one `zfsmgr-cli --serve` process and does everything through it: see below.

On **Windows** (OpenZFS for Windows) everything goes through the agent as well, with no Unix
tools needed. Some operations are not available there —the ZFS end of `send`, for example—
and the CLI says so instead of attempting them.

## Configuration

Connections live in `~/.config/ZFSMgr/config.json` (`%USERPROFILE%\.config\ZFSMgr` on
Windows), and the daemons' TLS material in `trust-store.json` next to it. Passwords and TLS
keys are encrypted under a data key that the **master password** opens (`master-password`
changes it), and so does any FIDO2 key registered with `master-key`. Several `zfsmgr-cli` can
run at the same time: writes are atomic and locked between processes, and only one
interactive session (the shell on a terminal, or the interface) runs at a time on each
machine.

A computer that has joined a network works in `~/.config/ZFSMgr/network/`: the signed
network document as the daemons serve it (`network.json`), what is only this computer's
(`local.json`: SSH key paths and preferred addresses) and the `config.json` and
`trust-store.json` made from the document. The daemons keep it in `/etc/zfsmgr/network.json`;
its secrets stay encrypted, and its signature lets a client reject one that a daemon altered.

## Building from source

Requirements: CMake 3.21 or later, a C++17 compiler, OpenSSL and, on Linux, libudev (for the
FIDO2 keys). The interface needs a JDK 21 and Maven.

```sh
./scripts/build-linux.sh              # builds/linux/zfsmgr-cli and zfsmgr_agent
mvn -f gui-java/pom.xml package       # gui-java/target/zfsmgr-gui.jar
```

All platforms are cross-compiled from a Linux host —Windows with MinGW, FreeBSD with a
sysroot, macOS with osxcross—, and `scripts/buildall-cross.sh` builds every platform and the
release package, `zfsmgr-<version>.jar`, into `builds/artifacts/`:

```sh
./scripts/provision-cross-targets.sh --windows --freebsd
./scripts/buildall-cross.sh
```

See `docs/cross-compiling-linux.md` for the toolchains. `scripts/release-github.sh <version>`
makes a release: it sets the version, builds, checks that every agent carries it, tags and
publishes the `.jar` and its checksum.

## The graphical interface

`zfsmgr-gui` (`gui-java/`) is a Java 21 window (Swing with FlatLaf) over the CLI: the same
`.jar` on Linux, macOS, Windows and FreeBSD. On macOS it is also `/Applications/ZFSMgr.app`,
and on Windows a Start menu shortcut. `zfsmgr-gui --check` says whether it finds Java 21.

It launches one process, `zfsmgr-cli --serve`: every action and every read is a shell
command line, so it has no business logic and no transport of its own, and it does
exactly what the same command does in the shell. The protocol is in `docs/protocolo_serve.md`.

## Keywords

OpenZFS CLI, ZFS command line manager, remote ZFS manager, ZFS replication, zfs send to file,
ZFS snapshot scheduling, zpool management, OpenZFS on Windows, OpenZFS on macOS.
