# OpenRC on QuokkaOS

Services are OpenRC scripts, as on Gentoo and Alpine: `/etc/init.d/<name>`
is an executable shell script starting `#!/sbin/openrc-run`, and
`/etc/conf.d/<name>` is a shell fragment of settings for it. Everything
here is written in Go for QuokkaOS (no OpenRC code); the scripts run in
QuokkaOS's own POSIX shell (`docs/shell.md`).

| Program | Package | What it does |
|---|---|---|
| `/sbin/openrc-run` | `cmd/openrc-run`, `internal/openrc` | runs a script: `openrc-run /etc/init.d/sshd start` |
| `/sbin/supervise-daemon` | `cmd/supervise-daemon`, `internal/daemon` | starts a service and keeps it running (the default supervisor) |
| `/sbin/start-stop-daemon` | `cmd/start-stop-daemon`, `internal/daemon` | starts/stops a daemon by pidfile or name, with a signal schedule |
| `/sbin/rc-service` | `cmd/rc-service` | `rc-service sshd restart`; `-l` lists, `-e` tests existence |
| `/sbin/rc-update` | `cmd/rc-update`, `internal/adapters/rclinks` | `rc-update add sshd default`, `del`, `show` — symlinks only, init not needed |
| `/sbin/rc-status` | `cmd/rc-status` | states by runlevel (asks init; reads `/run/openrc` without it) |
| `/sbin/openrc` | `cmd/openrc` | `openrc default`, `openrc shutdown`, `openrc reboot` (asks init) |
| `/bin/rc` | `cmd/rc` | the old names: `rc enable/disable/mask/unmask/start/stop/restart/status/list` |

## How a script runs

`openrc-run <script> <command> [args]`:

1. The environment is reset: a fixed `PATH=/sbin:/bin:/usr/sbin:/usr/bin`,
   `RC_SVCNAME`, `SVCNAME`, `RC_SERVICE`, `RC_INSTANCE` (instances only), and
   from the caller only `TERM`, `LANG`, `LC_*`, `RC_RUNLEVEL`, `RC_GOINGDOWN`,
   `EINFO_QUIET`, `EINFO_VERBOSE`. A service starts the same from init, from
   `rc-service` and from an admin's odd login shell.
2. The library (`internal/openrc/prelude.sh`) defines the default `start`,
   `stop` and `status` and the dispatcher.
3. `/etc/rc.conf` is sourced (plain variables).
4. `/etc/conf.d/<base>`, then `/etc/conf.d/<name>` for an instance (`net.eth0`
   reads `conf.d/net` and then `conf.d/net.eth0`) are sourced **under `set -a`**.
5. The script is sourced; its functions replace the defaults.
6. The command runs: `start`, `stop`, `restart`, `status`, `describe`,
   `depend`, or one of `extra_commands`, `extra_started_commands` (only while
   started), `extra_stopped_commands` (only while stopped).

`start` runs `start_pre`, `start`, `start_post` (each hook only if defined)
and records the state — `started`, or `failed` — in `/run/openrc`; a started
service is not started twice. `stop` mirrors it with `stop_pre`/`stop_post`.
`restart` is stop then start.

### conf.d reaches the process by name

**Every variable a `conf.d` file assigns is exported**, and so reaches the
started command's environment under its own name: `BINNACLE_HTTP=":8131"`
in `conf.d/binnacle` is `$BINNACLE_HTTP` to the script and
`BINNACLE_HTTP=:8131` in binnacle's environment. The script's own variables
(`command`, `command_args`, `pidfile` …) are shell variables and do not
leak. This is the rule the operator asked for ("env and param variables
auto added to the process by name"), done with POSIX `set -a` rather than a
list to keep in step.

### The default start

With no `start()` of its own, a script sets `command` (an absolute path) and
the default start runs it under the supervisor named by `supervisor`:

| Variable | Meaning |
|---|---|
| `command`, `command_args` | the program and its arguments |
| `command_user` | `user` or `user:group`; supplementary groups are cleared; an unknown user is an error, never root |
| `directory` | working directory |
| `output_log`, `error_log` | where its output goes (supervise-daemon: one file; default `/var/log/<name>.log`, rotated at 256 KiB by rename) |
| `required_files`, `required_dirs` | checked before starting |
| `ready_tcp=":8131"`, `ready_file=…`, `ready_timeout` | **readiness** (our extension): start returns once ready, so dependents never race a booting service |
| `respawn_policy` | `no`, `on-failure` (default), `always` |
| `respawn_delay` | `1s..30s` doubles between the bounds; one value is a fixed delay |
| `respawn_max`, `respawn_period` | give up after N starts within the period (5 per 60s) |
| `stop_timeout` | SIGTERM, then SIGKILL after this (10s) |
| `supervisor` | `supervise-daemon` (default) or `start-stop-daemon` |
| `pidfile` | supervise-daemon: its own pidfile (default `/run/supervise-<name>.pid`); start-stop-daemon: the daemon's |
| `command_background=yes` | start-stop-daemon: detach and write `pidfile` |
| `retry` | start-stop-daemon stop schedule: `TERM/30/KILL/5`, or seconds |

**`command_args` is split, never evaluated.** OpenRC passes it through
`eval`; here quotes group and are removed (`-title 'Quokka board'` is two
words) but `$`, backquotes, `;` and globs stay literal, so nothing that reaches
it from a conf.d value can run as code.

QuokkaOS supervises by default (OpenRC's default supervisor is
start-stop-daemon): a service worth declaring is worth restarting, as
`docs/init.md` has always said.

### Helpers

Built into openrc-run: `einfo`, `ewarn`, `eerror`, `ebegin`, `eend`,
`ewend`, `veinfo`, `vewarn`, `vebegin`, `veend` (`EINFO_QUIET`,
`EINFO_VERBOSE`), `yesno` (a value or a variable name),
`service_set_value`/`service_get_value` (and `save_options`/`get_options`),
`mark_service_started|stopped|starting|stopping|failed|inactive [name]`,
`service_started|stopped|… [name]`, and `checkpath`:

```
checkpath -d|-D|-f|-F|-p|-W [-m mode] [-o user[:group]] [-q] path…
```

`checkpath` never follows a symbolic link at the path, and refuses to change
a mode or owner when the path's directory is not owned by root — OpenRC's
CVE-2018-21269, where a service user swaps a file for a link to
`/etc/shadow` between the check and the `chown`.

## Dependencies

`depend()` declares `need` (hard: started first, its failure stops this
one), `use` (ordered after, if present), `want` (pulled in, not required),
`after`, `before`, `provide` (a virtual name such as `net`) and `keyword`.
`rc_need="…"` and the other `rc_<kind>` variables in conf.d add to them.

init evaluates each script's `depend` in its own process (no program may be
started from `depend()` there) and caches the result in
`/run/openrc/deptree.json`, keyed by the modification times of the script,
its conf.d files and rc.conf — only what changed is evaluated again. The
result feeds `internal/graph` unchanged: the start set is what a runlevel
enables plus what those `need` or `want`, transitively; cycles refuse their
own members and nothing else; a masked service is never started.

## Runlevels and init

Enabled is a symlink `/etc/runlevels/<level>/<name>` → `/etc/init.d/<name>`;
masked is `/etc/runlevels/masked/<name>`. init starts `sysinit`, `boot` and
then the target level (`-runlevel`, default `default`), each topological
level's services in parallel through `openrc-run <script> start`, which
returns once the service is ready. A service whose `need` did not start is
skipped with that reason. `rc-status` shows each service's state and why
it is not running.

`openrc <level>` stops what the new level does not want (in reverse order)
and starts the rest. `openrc shutdown|reboot|poweroff` stops everything in
reverse, level by level, each stop bounded (two minutes per script), runs
the `shutdown` level, syncs, and for reboot/poweroff asks the kernel.

init chooses script mode when `/etc/init.d` holds any script; the TOML
service files (`docs/init.md`) are then ignored. The TOML loader stays until
the board has booted on scripts.

## Not implemented

OpenRC's `rc_parallel` (levels are always parallel), `rc_depend_strict`,
hotplug/`inactive` services, `cgroups`, `rc-service --ifstarted`, the
`supervise-daemon --healthcheck-*` options, `start-stop-daemon --nicelevel`/
`--ionice`, and clustered short options (`-Sb`: write `-S -b`).
