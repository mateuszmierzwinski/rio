# fssd — the QuokkaOS file storage server

fssd turns the board's drives into network shares. An administrator signs in to a web panel,
mounts drives, makes **shares** (a directory on a drive), creates **users**, grants each user
read or read-write on each share, and turns each **protocol** on or off — globally and per share.
It runs on minikern (VisionFive 2) as a QuokkaOS service, and on a Linux PC for development.

| Protocol | Default port | Sign-in |
|---|---|---|
| HTTP — the panel, file browser, ranged downloads, resumable uploads, video playback | 8070 | panel session |
| FTP (passive 50000–50099) | 21 | user name + password |
| TFTP (read-only, network boot) | 69/udp | none — serves the one boot share |
| S3 (Signature V4, path-style) | 9000 | the user's S3 access key + secret |
| WebDAV | 8071 | HTTP Basic (user name + password) |

Every protocol but HTTP starts **off**; turn them on under *Protocols*. A share is reachable over
a protocol only when the protocol is on globally **and** ticked on the share, and a user sees a
share only when granted. Administrators have no implicit access to files: they grant themselves.

## First run

Open `http://<board>:8070/`. With no administrator yet, every page leads to **Create the
administrator**; that form works exactly once. The answer shows the administrator's S3 key pair —
**the secret is shown only then** (rotate it under *Users* if it is lost). Then:

1. *Drives* — mount the drives you want (read-write or read-only) and tick *at start* so fssd
   mounts them again after a reboot. Boot partitions are hidden; the system drive is never unmounted.
2. *Users* — create accounts; each gets its own S3 key pair, shown once.
3. *Shares* — name, drive, directory (browse), protocols, and who may read or write. Shares on
   one drive may not overlap (one inside another). Choose the TFTP boot share at the bottom.
4. *Protocols* — enable, set ports, FTP's passive range and public address, the S3 region.

## State

Everything lives in the state directory (`-state`, default `/var/lib/fssd`, mode 0700):
`config.json` (users with bcrypt hashes, shares, settings; written atomically, 0600),
`uploads.json` (resumable uploads in progress) and `seal.key` (the key that seals the S3
secrets, 0600 — losing it means rotating every S3 key). Partial uploads live in each share's
hidden `.fssd/` directory and are cleaned after 24 hours.

## Building

```bash
bazel build //userland/quokkaos/fssd/cmd/fssd:fssd_riscv64     # the board (static linux/riscv64)
bazel build //userland/quokkaos/fssd/cmd/fssd:fssd             # this PC
bazel build --stamp //userland/quokkaos/fssd/cmd/fssd:fssd_riscv64   # a release: version 1.0.<timestamp>
bazel cquery --output=files //userland/quokkaos/fssd/cmd/fssd:fssd_riscv64   # where the binary is
bazel test //userland/quokkaos/fssd/...
```

## Installing into a QuokkaOS root

```bash
ROOT=/path/to/quokkaroot
install -m 0755 "$(bazel cquery --output=files //userland/quokkaos/fssd/cmd/fssd:fssd_riscv64 2>/dev/null | tail -1)" "$ROOT/bin/fssd"
install -m 0644 userland/quokkaos/fssd/deploy/quokkaos/etc/init.d/fssd.toml "$ROOT/etc/init.d/fssd.toml"
ln -sf ../../init.d/fssd.toml "$ROOT/etc/runlevels/default/fssd.toml"
```

fssd runs as root on the board (mounting and ports below 1024 need it). Flags:

| Flag | Default | |
|---|---|---|
| `-state` | `/var/lib/fssd` | state directory |
| `-panel` | `:8070` | panel address |
| `-listen` | (every address) | IP the protocol servers bind (TFTP replies leave from it) |
| `-volumes` | `/proc/volumes` | minikern's drive list; when absent fssd runs in development host mode |
| `-mountinfo` | `/proc/self/mountinfo` | host mode: the mounts listed (never mounted by fssd) |
| `-volumes-root` | `/volumes` | where drives are mounted |
| `-max-put` | 64 GiB | largest single streamed `PUT /files/...` |
| `-version` | | print `fssd MAJOR.MINOR.BUILD` and exit |

## Development on a PC

```bash
mkdir -p /tmp/fssd/data/media /tmp/fssd/state
printf 'nvme0n1p1 xfs DATA data-uuid 1000000000 /tmp/fssd/data rw\n' > /tmp/fssd/volumes
fssd -state /tmp/fssd/state -panel 127.0.0.1:18070 -volumes /tmp/fssd/volumes -listen 127.0.0.1
```

A fake `/proc/volumes` line with a mount point makes a directory look like a mounted drive. Use
ports above 1024 for the protocols. `curl` checks each one:

```bash
curl ftp://user:pass@127.0.0.1:12121/media/file.txt
curl tftp://127.0.0.1:16969/file.txt
curl --aws-sigv4 aws:amz:us-east-1:s3 --user KEY:SECRET http://127.0.0.1:19000/media/file.txt
curl -u user:pass -X PROPFIND -H 'Depth: 1' http://127.0.0.1:18071/media/
```

## Security notes

The panel is plain HTTP on the LAN: anyone on the network path can read a session cookie or a
password in transit (FTP and WebDAV Basic share that property). Put fssd behind a TLS-terminating
proxy before exposing it further; the session cookie becomes `Secure` when the request is TLS.
Sign-ins are rate-limited across every protocol (5 failures per address and user, or 20 per
address, within 15 minutes lock for 15 minutes). Files a user uploads are never served as pages:
only video, audio, raster images and plain text are inline; everything else downloads, with
`nosniff` and a sandboxing CSP. Architecture and project rules: `CLAUDE.md`.

## TFTP and firewalls

A TFTP server answers each request from a **new port** (RFC 1350's transfer ID), so a client
behind a stateful firewall sees the data as unsolicited and drops it unless the firewall has the
TFTP helper (Linux: `nf_conntrack_tftp`; firewalld: the `tftp-client` service in the client's
zone). Boot loaders (U-Boot `tftpboot`, PXE ROMs, the Raspberry Pi bootloader) have no firewall
and are unaffected. On the board this was measured from QuokkaOS itself: a 20 MiB file at
blksize 1468 and at the default 512, digest-checked, 0.7 and 0.3 MB/s over loopback in
lock-step (`windowsize` makes it faster where the client supports it).

## Proven on the board (2026-11-03)

**Installed on the card and started by QuokkaOS at power-on** — no netboot: the board answers on
:8070 about 30 s after power is applied. From a PC, against that system: first-run setup (and its
refusal to run twice), drives listed without the boot partition, the NVMe drive mounted
**read-only** and shared (a write refused, its video streamed whole and by Range), all four
protocols started on their standard ports, a 20 MiB chunked upload sent out of order, HTTP download
and Range (206, tail range), FTP upload, download and listing, S3 PutObject/GetObject/ListObjectsV2
with Signature V4, WebDAV wrong-password 401, PUT, PROPFIND and ranged GET, then the clean-up and the
unmount. The same run passes with the root on netfs.

**The clock.** The board has no real-time clock. QuokkaOS's `timesyncd` (SNTP) sets it at boot and
hourly; fssd's service file orders itself after it (`use`). Without it S3 refuses every request as
"time too skewed" and file dates read 1970.

**The card is slow to write.** The SD card takes writes at about 0.4 MB/s (it reads at 16 MB/s), so
an upload to a share on the card goes at that speed; a share on the NVMe drive (mounted read-write)
or a USB drive does not have this limit. Transfers extend their own deadlines as they make progress,
so a slow disk slows an upload down without failing it.

The board work found a dozen kernel defects, all fixed in minikern (`docs/ROADMAP.md`, 2026-11-03):
no XFS rmdir; `unlinkat` ignoring `AT_REMOVEDIR`; `open`'s mode ignored; no `fchmod` or
`clock_settime`; AF_INET UDP `sendto` sent down the IPv6 path; a netfs root hiding mounted volumes; a
second volume's files unreadable; the SD controller not serialised (concurrent reads returned wrong
bytes); single-block SD writes; Go unable to resolve names.
