# QuokkaOS init and `rc`

init is PID 1 on the minikern kernel. It starts services in dependency
order, waits for each to be **ready** rather than merely running, supervises
what it started, reaps orphans, and answers `rc` over a Unix socket.

It never exits. A panic in a request handler is contained, a service that
cannot start is logged, a filesystem that refuses a write is reported — all
because a kernel whose PID 1 exits panics, and then nothing on the board is
diagnosable.

## Services are OpenRC scripts

Since the OpenRC port (TASK.md O1–O6), a service is an OpenRC script,
`/etc/init.d/<name>`, with its settings in `/etc/conf.d/<name>`; init runs
each through `openrc-run`, and `supervise-daemon` supervises it. **The
whole of that is in [`openrc.md`](openrc.md)** — scripts, conf.d (every
variable it sets reaches the process by name), the helpers, `depend()`,
the tools (`rc-service`, `rc-update`, `rc-status`, `openrc`).

What this page describes still holds for scripts, because the same code
does it: the start set and ordering (`internal/graph`), cycles refused per
subgraph, masking, broken symlinks logged and skipped, readiness before a
dependent starts (supervise-daemon waits for it), the restart policy and
its three behaviours below (supervise-daemon *is* init's supervisor over
one service), log capture and rotation by rename, PID 1 never exiting, and
reverse-order shutdown with bounded stops (`openrc shutdown`). Runlevel
links carry the script's plain name, and an instance's base is what precedes
the **first** dot (`net.eth0`), as in OpenRC.

**Scripts are the only format.** The TOML service files init read before the
port were removed once the board booted on scripts (2026-12-15); a leftover
`*.toml` in `init.d` or a runlevel is ignored and reported, never run. An
`init.d` with no scripts boots with nothing started, and says so.

**`/run` is emptied when init starts as PID 1.** OpenRC keeps a service's
state there and relies on it being a fresh tmpfs; on the board it is a
directory on the root volume, and a reboot found every service still marked
started — init started nothing and sshd stayed down. Only PID 1 does it, so
an init run by hand elsewhere cannot empty that machine's `/run`.

## `conf.d`

`/etc/conf.d/<name>` is paired with the script of the same name and is a
shell fragment, sourced by `openrc-run` before the script **under `set -a`**:
every variable it assigns is exported and reaches the started command by
name (`openrc.md` has the whole rule, with `rc.conf` and instances).

The package owns `init.d`; the admin owns `conf.d`. That is why conf.d is
read after `rc.conf` and wins: an upgrade rewrites the script and must not
silently discard a local setting.

## Environment

**Init's own environment is never inherited.** `openrc-run` starts with
`PATH=/sbin:/bin:/usr/sbin:/usr/bin`, `HOME=/root` and `TERM=linux`, then
what `rc.conf` and conf.d export; what a service sees does not depend on how
init was started.

## Instances

`/etc/init.d/net.eth0`, a symlink to `net`, is instance `eth0` of `net`. It
reads `/etc/conf.d/net` and then its own `/etc/conf.d/net.eth0`, and gets
`RC_INSTANCE=eth0`. A base service has no `RC_INSTANCE` at all, so a program
need not tell an empty value from an unset one.

## Runlevels

`sysinit`, `boot`, `default`, `shutdown`, started in that order. The order is
fixed, so a directory appearing under `/etc/runlevels` cannot insert itself
into the boot sequence.

- **Enabled** is a symlink `/etc/runlevels/<level>/<name>` →
  `/etc/init.d/<name>` (`rc-update add <name> <level>`).
- **Masked** is `/etc/runlevels/masked/<name>` — never started, *even as a
  dependency*. A dependent then fails with `needs <name>, which is masked`.
- **A change of level keeps `sysinit` and `boot`.** `openrc default` stops
  what the new level does not want, but never what the levels booted before
  it started — as in OpenRC. (Until 2026-12-15 it stopped them, which would
  have taken timesyncd, in `boot`, down with it.)
- **Only what a runlevel enables is started**, plus what those services `need` or
  `want`, transitively; `use`, `after` and `before` only order. (Until
  2026-12-14 init started every file in `init.d` and ignored the runlevel, so
  `rc disable` did nothing at the next boot.)
- A hard `need` starts a service whether or not it is enabled.
- A **broken symlink is logged loudly and skipped**; the boot continues. It
  is the ordinary residue of a removed package, and stopping for one would
  leave a machine down for a cosmetic reason.

## Dependencies and start order

Every script's `depend()` is read (cached in `/run/openrc/deptree.json`),
`provide` names resolved, and the graph built.

**Cycles refuse a subgraph, not the boot.** The members are refused and the
cycle printed by name — `a -> b -> c -> a`, so an admin can see which edge to
remove — and everything unrelated still starts. An init that gave up on the
whole runlevel over one bad pair would leave a machine with no network and no
console to fix it from.

Each topological level starts in parallel. **A dependent starts only once its
hard dependencies are ready**, which is the readiness check having passed,
not a PID existing: a service binds its port some time after `execve`
succeeds, and a dependent started on the PID races it.

Shutdown runs in reverse order and honours each service's stop timeout.
Reverse, so a service stops before what it depends on — stopping a database
before its clients buries the real reason for the shutdown under a page of
client errors.

## Supervision

Restart per `respawn_policy` with exponential backoff between the two bounds
of `respawn_delay`. Past `respawn_max` starts in `respawn_period` the service
is marked **failed** and not retried: retrying for ever spends the board on
something that will not work.

Three behaviours worth knowing:

- A **signalled** exit is not a failure under `on-failure`. A service killed
  by its own stop sequence did what it was told; treating that as failure
  makes shutdown start everything again.
- The limit is a **rate**, not a lifetime total. Starts that leave the window
  are forgotten, so a service failing once an hour is restarted for ever.
- **Becoming ready clears the backoff.** Otherwise a service that restarts
  once a week reaches the maximum delay after a few months and then takes
  thirty seconds to recover from a transient fault.

Each service's stdout and stderr go to `/var/log/<name>.log`, capped, with
**one** rotated file beside it. Rotation is by rename because this kernel has
no `ftruncate` — and a rotation that fails keeps writing rather than losing
the output, which is probably the output explaining why it failed.

## `rc`

`rc` is now a compatibility name: with scripts, `enable`/`disable` are
`rc-update add`/`del`, `start`/`stop`/`restart`/`status` run the script
through openrc-run as `rc-service` does, and `list` is init's list. Names
and runlevels are checked first, so neither can step out of
`/etc/runlevels` (`rc disable ../../x` used to remove whatever it pointed at).

```
rc enable <name> [level]    # default level: default
rc disable <name> [level]
rc mask <name> | unmask <name>
rc start|stop|restart|status <name>
rc list
```

`enable`, `disable`, `mask` and `unmask` **only edit symlinks and work with
init not running** — which is what makes them usable from a rescue shell. A
machine whose init will not start is exactly the machine where a service
needs disabling.

`enable` refuses a service that does not exist, rather than creating the
broken symlink init would then log at every boot.

`list` asks init over `/run/quokka/init.sock`: one line of JSON each way. A line rather than a length prefix, because a prefix miscounted by one
desynchronises a stream for ever and this channel carries a shutdown command.

## What this kernel cannot do yet

From `docs/syscall-gaps.md`, and each degrades with a message rather than
hanging:

- **`fchmodat`/`fchownat` are absent**, so `checkpath -d -m 0750 -o www /run/x`
  creates the directory but logs that the mode or owner could not be set. A
  script asking for `0750` and getting `0755` is a security difference the
  admin is told about rather than left to discover.
- A Unix socket path is limited to about 108 bytes by the address structure.
  `/run/quokka/init.sock` is well inside it; a long `-socket` path fails with
  `invalid argument`, which is worth knowing because the message does not say
  so.
