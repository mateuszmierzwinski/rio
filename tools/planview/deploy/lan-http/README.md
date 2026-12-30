# planview on the local network and the VPN

The development board, the reviews and **the plan's master copy** on one machine that everybody's browser and every
agent's command line reach (Matt, 2026-12-29). Plain HTTP: see "HTTPS" at the end.

## What runs where

| | |
|---|---|
| The machine | the workstation, `192.168.86.119` on the local network and `10.9.0.20` on the VPN |
| The binary | `bazel build //tools/planview` (x86-64), copied over |
| The plan | a clone of the repository in `~/rio-plan`; **its `docs/plan/` is the master copy** of `devplan.csv`, `reviews.csv` and the attachments |
| The settings | `~/.config/planview/planview.env`, mode 0600: the token, the networks served, the title |
| Served to | `192.168.86.0/24` and `10.9.0.0/24` (`-allow`), and the machine itself; everyone is asked the token |

## Two ways to install

**Without root, as a user's service (how it runs now):** port 8088 itself, no nginx.

```sh
bazel build //tools/planview
scp bazel-bin/tools/planview/planview_/planview tools/planview/deploy/lan-http/* workstation:planview-bundle/
ssh workstation 'cd planview-bundle && ./install-user.sh ./planview https://github.com/<owner>/rio.git'
tools/planview/plan_remote.sh seed        # once: this checkout's plan becomes the master copy
```

It makes a token the first time and says where it is. The service runs while the user is logged in, or always once
`loginctl enable-linger` is allowed. Fedora's workstation firewall already lets ports above 1024 in.

**With root, behind the shared nginx (CLAUDE.md Rule 26):** loopback only, a user of its own, `plan.rio.lan` on port 80.
Needs the internal DNS record `plan.rio.lan` → the machine, a clone at `/var/lib/rio/planview/repo` owned by
`rio-planview`, and `PLANVIEW_TOKEN` set in `/etc/rio/planview.env`; then `sudo ./install.sh ./planview`. It installs the
vhost only as a new file, runs `nginx -t` before reloading, and opens `http` in firewalld.

## First visit

Open `http://192.168.86.119:8088/?token=<the token>` once (or `http://10.9.0.20:8088/…` over the VPN). The browser keeps a
cookie for 30 days. Scripts send `Authorization: Bearer <the token>`.

## Working with a master copy that is elsewhere

| | |
|---|---|
| An agent changes the plan | `tools/planview/plan_remote.sh run -update K4.3 -status doing` (planview runs there, under the same lock as the board) |
| Before a commit that carries plan changes | `tools/planview/plan_remote.sh pull`, then `planview -check docs/plan/devplan.csv`, commit, push |
| After a push | `tools/planview/plan_remote.sh docs`: the documents there follow `origin/main`; the plan files stay the master's |

A review's approval is of the document's text as the master copy has it: run `docs` after pushing a document that waits.

## Verify, operate

```sh
curl -s http://192.168.86.119:8088/healthz                 # ok
systemctl --user status planview; journalctl --user -u planview -n 50
systemctl --user restart planview
cp -a ~/rio-plan/docs/plan ~/rio-plan-backup-$(date +%Y%m%d)  # the plan is also in git, after every pull and commit
```

## HTTPS

This bundle is HTTP on networks that are yours. The token and the cookie cross them in the clear: do not forward the
port to the internet. With a real name and certificate, a `deploy/https/` beside this one terminates TLS at nginx; the
service itself does not change.
