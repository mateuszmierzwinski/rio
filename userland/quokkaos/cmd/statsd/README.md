# statsd

The board's state — processors, memory, mounts, processes — as a web page,
read from minikern's `/proc` and `/sys`. A QuokkaOS service (`/etc/init.d/statsd.toml`).

```bash
bazel build //userland/quokkaos/cmd/statsd:statsd_riscv64   # the board's binary
statsd -addr :8080 -every 2s
```

| Path | |
|---|---|
| `/` | the page |
| `/api/stats` | the latest snapshot, JSON |
| `/healthz` | `ok` |
| `/static/<file>` | embedded assets (files only, no listings) |

The state is sampled every `-every`, never per request, so the cost is fixed
however many clients poll. The server sets read/write/idle timeouts and
CSP / `nosniff` / `DENY` framing headers.

**Unauthenticated, read-only and on every interface by default**: it shows
process names, users and mounts to anyone who can reach the port. Bind it
to a LAN address (`-addr 192.168.86.247:8080`) and keep it off untrusted networks.
