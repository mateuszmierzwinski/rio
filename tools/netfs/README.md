# netfs

A directory on this workstation, served to minikern so the board can run
programs and init systems without rebuilding an image or touching its disks.

```bash
bazel build //tools/netfs:netfsd
netfsd -dir ~/vf2/netroot -v                 # framed protobuf on 192.168.86.119:8081
netfsd -dir ~/vf2/netroot -grpc :8082        # plus the NetFS gRPC service
```

Board command line: `minikern.netfs=192.168.86.119:8081` mounts the export at
`/net` (`minikern.netroot` mounts it at `/`); `minikern.run=/net/bin/<prog>`
runs a program from it.

Wire format (`proto/netfs.proto`): each call is one `Request` answered by one
`Response`, framed as `"MKFS" u32 | length u32 | message`, little-endian. The
kernel speaks this framing because it has no HTTP/2; gRPC clients use the
`NetFS.Call` RPC, which is the same dispatch. Paths are confined to `-dir`
by `os.Root`. Every file on the export is reported as root's.

## Security — read before running it anywhere but your desk

**The protocol has no authentication and no encryption.** Anyone who can
reach the port can read — and unless `-readonly` is given, change — every
file under `-dir`. It is a development tool for a board on the same desk.

- `-allow 192.168.86.247` (comma-separated addresses or prefixes) refuses
  every other client; without it the server warns at start-up.
- `-readonly` refuses WRITE, MKDIR, UNLINK, TRUNCATE, RENAME and CHMOD (`EROFS`).
- CHMOD sets permission bits only: setuid, setgid and sticky are refused
  (`EPERM`), so a client cannot make a setuid file owned by the account
  netfsd runs as.
- `-max-conns` (64) bounds open connections per transport, `-idle` (10m)
  closes idle ones; frames are capped (`MaxFrame`), one READ/WRITE at 64 KiB,
  a file at 4 GiB, a listed directory at 100,000 entries, a path at 4096 bytes.
- Paths stay inside `-dir` by `os.Root` (`..`, absolute paths and symlinks
  pointing out are refused); FIFOs and devices are refused, not opened.
- Never export a directory holding secrets, and never bind a public address.
