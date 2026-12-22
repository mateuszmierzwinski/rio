# libwayland 1.26.0, ported to RIO (plan E4.8)

| | |
|---|---|
| Upstream | https://gitlab.freedesktop.org/wayland/wayland, release 1.26.0 (2026-07-16) |
| Archive | `wayland-1.26.0.tar.xz`, sha256 `64176eaa46e4969903e286f8e5ef8331affc17fdf03ac9b58381d2b23162b7a3`; signature good, Simon Ser `34FF 9526 CFEF 0E97 A340 E2E4 0FDE 7BE0 E88F 5E48` |
| Protocols | `protocol/wayland.xml` from the same archive; `protocol/xdg-shell.xml` from wayland-protocols 1.50 (`wayland-protocols-1.50.tar.xz`, sha256 `4460c20cfcf68b994a5ee206ed15fc19ad312f16c96075186e83b0e3f4aa48a5`; signature good, Daniel Stone `A66D 805F 7C93 29B4 C5D8 2767 CCC4 F07F AC64 1EFF`) |
| Vendored | 2026-12-21 |
| Licence | MIT (`COPYING`, `COPYING.wayland-protocols`); every file keeps its copyright lines |

## Kept

`src/`: `connection.c`, `wayland-client.c`, `wayland-server.c`, `event-loop.c`, `wayland-shm.c`, `wayland-util.c`,
`wayland-os.c` and their headers, `timespec-util.h`, and `scanner.c` (the host tool that made `generated/`).
`wayland-version.h` is `wayland-version.h.in` with the version filled in. `config.h` is written by hand: what
upstream's meson finds on Linux with musl or glibc.

Dropped: the cursor and EGL libraries (they come with GTK, E4.9), the tests, docs, `embed.py` (the scanner's DTD
check is not built: it needs libxml2).

## Changed (RIO), all in `src/connection.c` and two new files

Upstream moves a byte stream over a Unix socket with `sendmsg`/`recvmsg` and `SCM_RIGHTS`. RIO has no such
sockets for this; it has kernel ports (X1.3), which carry **whole messages** of bytes and descriptors. So:

- `src/rio-transport.{h,c}` (new, MIT, RIO's): send and receive one whole message, at most 4096 bytes
  (`WL_MAX_MESSAGE_SIZE`) and 28 descriptors (upstream's `MAX_FDS_OUT`). On the host it is a `SOCK_SEQPACKET`
  socket, which keeps message boundaries and carries descriptors the same way; the board's ports version follows
  X1.3.
- `wl_connection_flush` sends the out ring as such messages, every waiting descriptor (up to 28) with the first
  bytes, so none arrives after the bytes that name it. `build_cmsg` and the one-byte send it needed are gone.
- `wl_connection_read` takes messages whole, and only while the in ring (and fds ring) has room for one whole
  message more; otherwise it stops and the rest stay queued in the kernel, where the descriptor keeps reporting
  them to whatever polls it (GTK's main loop polls it directly, so nothing may wait in user space unseen).
  `decode_cmsg` is gone.
- The in ring's bound is one power of two above the others, so a message begun in it can always be finished by
  the next whole one.
- `struct wl_connection` gains `out_fd`: messages go out on a descriptor of their own (the peer's port), `fd`
  itself on a socket; `wl_connection_set_out_fd` sets it and `wl_connection_destroy` closes it.

Upstream's unused ring helpers (`ring_buffer_put_iov`, `ring_buffer_tail`, `ring_buffer_is_max_size_reached`)
went with the code that used them.

### On the board: kernel ports (2026-12-22)

- `src/rio-port.{h,c}` (new, MIT, RIO's): minikern's `PORT_SEND`/`PORT_RECEIVE` (kernel `ports.h`), and the
  handshake: a client sends its own private port on the named port `core.servers.display.wayland` (`HELLO`); the
  server answers on it with a private port of its own for that client (`WELCOME`). A port sent as a handle arrives
  as a send-only descriptor, so neither side can read the other's.
- `rio_transport_send`/`_receive` try the port first and fall back to the socket where the kernel answers ENOTTY,
  so one library serves the board and the host tests. `rio_transport_connect`, `_listen` and `_accept` are the
  handshake; `accept` receives into room for the largest message the kernel allows (64 KiB, 28 handles), so no
  hello can be too big to take and block those after it, and a malformed one is thrown away whole.
- `wayland-client.c`: `wl_display_connect` (with no `WAYLAND_SOCKET`) tries the display server's named port first
  (`connect_to_port`), then a socket as upstream does. A port that answers, refusing included, is the answer.
- `wayland-server.c`: `wl_client_create`'s body is `client_create`, shared with the new `wl_client_create_rio`
  (`src/rio-wayland-server.h`): a port's client, whose messages go out on a descriptor of their own and which has
  no socket to ask for credentials (they read as nobody's; who may connect is the named port's policy).
- `build_board.sh`: either side's objects for the board, which displayd's and simple-shm's board builds link.

## Generated

`generated/` holds the scanner's output for both protocols (client and server headers, private code), made by
`regen_protocols.sh` with upstream's own scanner (host build against the B5 sources' expat) and committed, so no
build runs a generator.

## Tested

`test/transport_test.c` (RIO's): upstream's client and server on a pair, 41 `wl_shm` pools passed as memfds (40 of
them queued at once, more than one message carries) whose pixels arrive intact, and a 36 KB burst past the server's
4 KB ring. Clean under ASan (leaks included), UBSan and TSan.

On the board (kernel s25t, refs/ui/2026-12-22-wayland-on-ports.txt): weston's unmodified simple-shm connects to
displayd through the named port, draws and animates; a copy of it the policy does not name is refused.
