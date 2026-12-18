# boardfs — reach the VisionFive 2's filesystem over the network

A small file service for the board that `minikern` runs on, and a client for
this workstation. It exists to end a specific waste: answering any question
about the board's filesystem — *what is in `/var`? is that a directory? what
did the kernel actually write?* — used to cost a full board run with a
`kprintf` added for the occasion, roughly four minutes each, and four of them
went into one `ENOTDIR` that a directory listing would have answered at once.

**It is not part of the kernel and is never shipped as one.** It is an
ordinary static Go binary for `linux/riscv64`, loaded like any other user
program, and the kernel neither knows nor cares that it exists. That is the
point: it is a *test instrument*, and an instrument that needs the thing it
measures to be modified for its benefit is not one.

## Why not rsync itself

rsync's wire protocol is a negotiated, versioned, multiplexed stream with a
rolling-checksum delta algorithm on top. Implementing it would be a project
rather than a tool, and almost none of it earns its place here: the board's
files are small, the link is a quiet LAN, and what is actually needed is
*look, fetch, replace*. So the protocol below is deliberately dull — text
commands, one length-prefixed payload — which also means it can be driven by
hand with `nc` when the client itself is the thing under suspicion.

The delta transfer is the one rsync feature worth wanting later, and the
protocol leaves room for it: `STAT` already returns a size and a digest, so a
client can decide whether a `PUT` is needed before sending anything.

## The protocol

One command per line, ASCII, on a TCP connection. Replies begin `OK` or
`ERR`. A payload follows the reply line and is exactly as long as the reply
says, so a reader never has to guess where it ends.

| Command | Reply | Payload |
|---|---|---|
| `LIST <path>` | `OK <count>` | `<count>` lines: `<kind> <size> <name>` |
| `STAT <path>` | `OK <size> <mode> <sha256>` | — |
| `GET <path>` | `OK <size>` | `<size>` bytes |
| `PUT <path> <size>` | `OK` | the client sends `<size>` bytes first |
| `MKDIR <path>` | `OK` | — |
| `RM <path>` | `OK` | — |
| `PING` | `OK <uptime-ns>` | — |

`kind` is `d` for a directory, `f` for a file, `?` for anything else.

## Running it

On this workstation:

    bazel build //tools/boardfs/cmd/boardfsd  # the board binary
    bazel run //tools/boardfs/cmd/boardfs -- -addr 192.168.86.247:9900 ls /

On the board, as the loaded program:

    python3 test/hil/board.py "" -p <the boardfsd binary> -t 600

`PING` first: it proves the board is reachable and the service is up without
touching the filesystem at all, which matters because the filesystem is the
thing usually under suspicion.
