# relhubd on the local network and the VPN

The release hub on one machine, behind the shared nginx, over plain HTTP (CLAUDE.md Rule 26). Plain HTTP is acceptable
here for a stated reason: **the hub is not what a board trusts.** `rio-get` checks every program against a publisher key
held on the board, so somebody who can read or change this traffic can stop an update but cannot make a board install
anything. What HTTP does expose is the publish token on its way from `relsign`: see "HTTPS" at the end.

## What runs where

| | |
|---|---|
| The service | `relhubd`, listening on `127.0.0.1:8140` only; nginx owns port 80 as `releases.rio.lan` |
| The binary | `/opt/rio/relhub/relhubd` |
| The releases | `/var/lib/rio/relhub/releases/<name>/<version>/<target>/{artifact,release.json}` (systemd `StateDirectory`, `DynamicUser`) |
| The publish token | `RELHUB_TOKEN` in `/etc/rio/relhub.env`, mode 0600, root's; never in the unit or the repository |
| The trusted publishers | `/etc/rio/relhub-keys.d/*.pub` (public keys; a release signed by none of them is refused) |
| Served to | `192.168.86.0/24` and `10.9.0.0/24`, by the vhost's `allow` lines |

## Prerequisites

- The internal DNS record `releases.rio.lan` → the machine (or a line in each caller's `/etc/hosts`).
- The machine's architecture: the command below builds for the machine it runs on (x86-64 on the workstation).
- nginx installed and running; `curl` for the health check.
- The publisher's public key file (`relsign keygen` writes it as `<key id>.pub`).

## Install

```sh
bazel build //tools/relhub/cmd/relhubd                      # a release build adds --stamp (Rule 28.1)
cp "$(bazel cquery --output=files //tools/relhub/cmd/relhubd 2>/dev/null)" /tmp/relhubd
scp /tmp/relhubd tools/relhub/deploy/lan-http/* <key id>.pub host:relhub-bundle/
ssh host
cd relhub-bundle
sudo ./install.sh ./relhubd ./<key id>.pub      # the first run installs /etc/rio/relhub.env and stops
sudoedit /etc/rio/relhub.env                    # set RELHUB_TOKEN:  head -c 32 /dev/urandom | base64
sudo ./install.sh ./relhubd                     # the second run starts the service and the vhost
```

`install.sh` is safe to run again (an upgrade is the same command with a new binary). It installs the vhost only as a new
file, `/etc/nginx/conf.d/rio-releases.conf`, never touching an existing one, runs `nginx -t` before reloading, opens
`http` in firewalld where it runs, and checks `/healthz`.

## First publish

There is no administrator account and nothing to bootstrap beyond the token and the key. On the publisher's machine:

```sh
install -m 0600 /dev/null ~/.config/rio/hub-token && $EDITOR ~/.config/rio/hub-token    # the same token
relsign publish -hub http://releases.rio.lan -token-file ~/.config/rio/hub-token \
    -key ~/.config/rio/<key id>.key -name hello -version 1.1.1798000000 -file ./hello -description "Says hello"
```

## Verify

```sh
curl -s http://127.0.0.1:8140/healthz                       # ok   (on the host)
curl -s http://releases.rio.lan/healthz                     # ok   (from the network, through nginx)
curl -s http://releases.rio.lan/api/index.json              # {"programs":[...]}
curl -s -o /dev/null -w '%{http_code}\n' -X POST http://releases.rio.lan/api/publish     # 401: the token is asked for
systemd-analyze security relhubd                            # the unit's sandboxing, scored
```

## Operate

```sh
journalctl -u relhubd -n 50            # one line per publish and per refused publish; never the token
systemctl restart relhubd              # also after adding or removing a key in /etc/rio/relhub-keys.d
sudo tar -C /var/lib/rio -czf relhub-$(date +%Y%m%d).tgz relhub      # backup: the releases are plain files
```

- **Releases are immutable.** A wrong release is fixed by publishing a higher version. Removing one is a root's `rm -r` of
  its directory under `/var/lib/rio/relhub/releases/`, and does not un-install it anywhere.
- **Changing the token:** edit `/etc/rio/relhub.env`, restart. **Withdrawing a publisher:** remove its `.pub` here *and*
  from every board's `/etc/rio/hub-keys.d/`; the boards are the ones that matter.
- The hub's own `-allow` flag is not used in this profile: behind nginx every caller is `127.0.0.1`, so the vhost's
  `allow` lines decide. `-allow` is for running `relhubd` on a LAN address without nginx.

## HTTPS

This bundle is HTTP behind nginx. The publish token crosses the network in a header, so on this profile publish from the
hub's own machine or over the VPN, and treat the token as a shared LAN secret, not as the thing that protects boards
(the publisher's signature does that). When a real domain and certificate exist, add `deploy/https/` beside this one:
the same unit, a vhost that listens on 443 with the certificate and redirects 80, and `hub = https://…` in each board's
`/etc/rio/hub.conf` (`rio-get` and `relsign` already speak https). Nothing in `relhubd` changes.
