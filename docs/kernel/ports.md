# Ports carrying handles (plan X1.3)

Status: **approved by Matt 2026-12-22** (panel, with the limits of §4 raised as below); implemented 2026-12-22
(`kernel/src/kernel/ports.h`, `kernel/src/core/portq.h`), tested on the board (`tests/ports/`). Needed first by Wayland (E4.8): a program hands the server
a memfd holding its pixels (`wl_shm.create_pool`), and the server hands the program the keyboard map, both as file
descriptors. Then by libpulse (E3.4) and anything else that must hand a file to another program.

## 1. What Matt decided (2026-12-21)

X1.3 now, as BeOS-style **ports carrying handles**: not sockets, not a special case for Wayland.

## 2. The model

A **port** is a kernel queue of messages. A message is up to 64 KiB of bytes and up to 28 **handles**: open
descriptors of the sender's, which the receiver gets as descriptors of its own. A handle is a capability: it cannot be
forged, only given; giving one is the only way another program gets it.

| Kind | Made by | Reached by |
|---|---|---|
| **Named port** | the policy (as named areas: `/etc/rio/areas.d`, the same `areactl`): `port core.servers.display.wayland owner=/sbin/displayd send=/bin/...` | the owner opens it to receive; members open it to send; the kernel checks who they are exactly as for named areas (path, inode and size as at `exec`, root-owned and root-writable only, SHA-256 when measured) |
| **Private port** | any program: `open("/dev/port-new")` gives a port only it holds | whoever it hands that port's descriptor to, as a handle in a message: that is how a reply comes back |

So a connection is: the client opens the named port, makes a private port for replies, and sends it as a handle in
its first message. From then each side writes to the other's port. Nothing else is needed to be a server.

## 3. The interface (no new system calls: X1.5 is later)

- `/dev/port/<name>`: `open` O_WRONLY to send (a member), O_RDONLY to receive (the owner, one holder at a time).
- `/dev/port-new`: `open` O_RDWR gives a private port; the descriptor receives, and a `dup` of it given as a handle
  lets the other side send.
- `ioctl(PORT_SEND, struct port_message *)` and `ioctl(PORT_RECEIVE, struct port_message *)`: a code, a byte buffer
  and its length, a handle array and its count. RECEIVE blocks (or `EAGAIN` with O_NONBLOCK); `poll` says `EPOLLIN`
  when a message waits, `EPOLLOUT` while the queue has room.
- A message's handles are taken at SEND (the kernel holds a reference to each file) and installed at RECEIVE as new
  descriptors in the receiver (close-on-exec), returned in its handle array.

## 4. Limits and failure

- A port's queue holds 128 messages or 2 MiB, whichever comes first (Matt, 2026-12-22); SEND on a full queue blocks
  (or `EAGAIN`). All ports together hold at most 32 MiB, so that many ports cannot add up to the kernel's memory.
- 64 KiB a message, 28 handles a message (Wayland's own most in one send, `MAX_FDS_OUT`, so its library sends
  what it would have sent in one `sendmsg` as one message); a handle must be one of the sender's open descriptors (`EBADF`
  otherwise). A port's own descriptor may be sent (that is the reply mechanism); a named port's receive end may not.
- When the receiving end closes, the queue's messages are thrown away and their handles let go; a later SEND gets
  `EPIPE`. When the last sender closes, RECEIVE gets 0 (end) once the queue is empty.
- A receiver that does not want handles (RECEIVE with room for none) gets `EMSGSIZE` and the message stays: a handle is
  never silently dropped, because dropping it leaks nothing but loses a file the sender meant to give.

## 4a. Receive rights never travel (settled in the implementation, 2026-12-22)

§2's "a `dup` of it given as a handle lets the other side send" is taken literally: a private port's receiving
descriptor, sent as a handle, arrives as a new descriptor that can **only send** to that port (RECEIVE on it is
`EBADF`). A named port's receiving descriptor is refused as a handle (`EINVAL`). So a receive end is never in a
queue, which is how decision 4 holds: no message can carry a port's own receiver, and every queue is freed when its
receiver closes. RECEIVE returns 1 for a message and 0 for the end.

## 5. Security (to be the CVE tests)

From the attacker's side, each a refusal: a non-member opening a named port; a member opening the receive end; a
handle number that is not the sender's (`EBADF`), or one closed between SEND and RECEIVE (the kernel holds it: the
receiver still gets the file); a message past 64 KiB or 28 handles; a queue flooded (blocks or `EAGAIN`, never kernel
memory without bound); handle counts and lengths that do not match the buffers (`EINVAL`, never a read past them); a
port descriptor passed through a chain back to its owner (allowed, and harmless); receive-end descriptors in a
message (`EINVAL`). The class: SCM_RIGHTS bugs (descriptor reference leaks, use-after-free in garbage collection of
in-flight descriptors, Linux's long list), Mach port right confusion, binder handle forgery.

**In-flight cycles**: a port holding a message whose handle is that same port's receive end could never be freed
(SCM_RIGHTS's garbage-collector problem). It is refused at SEND rather than collected later.

## 5a. How Wayland uses it (E4.8, added 2026-12-21 before review)

libwayland is MIT and is ported, not rewritten (its files keep their copyright lines): only its transport changes.
`wl_connection_flush` sends what `sendmsg` would have sent (bytes and up to 28 descriptors) as one message;
`wl_connection_read` takes one. A client connects by sending, on the named port
`core.servers.display.wayland`, a message holding its private port; the server answers on it with a message
holding a private port of its own for that client to send to. Each side's receive descriptor is what its loop polls
(`wl_display_get_fd`, the server's event loop). Until the kernel has ports, the host tests run the same transport
over a `SOCK_SEQPACKET` socket pair, which keeps message boundaries and carries descriptors the same way.

## 6. Verification

1. Host tests for the pure parts (message and handle-array checks, queue accounting).
2. The board: a server and a client on a named port, a private reply port handed over, a memfd handed over and mapped by
   the receiver (the Wayland case), every refusal of §5, the Go gate green.
3. Then E4.8 builds libwayland's connection on it.

## 7. Decisions for Matt

1. **Ports in the same policy as named areas** (`port <name> owner=<program> send=<program> ...`), loaded by `areactl`?
2. **Devices and ioctls** (`/dev/port/<name>`, `/dev/port-new`), no new system calls until X1.5?
3. **The limits**: 64 messages or 1 MiB a queue, 64 KiB and 28 handles a message? (Matt: 128 messages and 2 MiB a
   queue; 64 KiB and 28 handles a message.)
4. **In-flight cycles refused at SEND** rather than collected?
