# vncd

The board's framebuffer, `/dev/fb0`, served to a VNC viewer — view only. A
QuokkaOS service.

```bash
bazel build //userland/quokkaos/cmd/vncd:vncd_riscv64     # the board's binary
install -m 0600 /dev/null /etc/vncd/passwd && echo 'secret' > /etc/vncd/passwd
vncd -passfile /etc/vncd/passwd -addr :5900             # VNCD_PASSFILE also sets it
```

| Flag | Default | |
|---|---|---|
| `-addr` | `:5900` | where to listen |
| `-fb` | `/dev/fb0` | the framebuffer (32-bit XRGB) |
| `-passfile` | `$VNCD_PASSFILE`, else `/etc/vncd/passwd` | the password, first line, **mode 0600** |
| `-name` | `minikern` | the desktop name a viewer shows |

**What it protects, and what it does not.** VNC authentication is a DES
challenge over the first eight bytes of the password (RFC 6143 §7.2.2): it
keeps casual viewers out, and nothing more. The screen itself travels
**unencrypted**, and an eight-byte password can be guessed offline by anyone
who records one exchange. So vncd refuses to start without a password,
refuses a password file anyone but its owner can read, re-reads it for every
attempt instead of keeping it, and locks an address out for a minute after
five failures — and it belongs on the LAN or behind an SSH tunnel
(`ssh -L 5900:board:5900 …`), never on an untrusted network.

Limits per server: four sessions, a ten-second handshake, 1 MiB of client
clipboard (discarded), 256 encodings per message. Keyboard and pointer input
is read and ignored.

`cmd/vncprobe` is the client the board suite judges it with
(`test/hil/suite.py`, "§10: the VFB seen from the PC over VNC").
